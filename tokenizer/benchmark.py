#!/usr/bin/env python3
"""Benchmark existing SentencePiece models; no training or network access.

Usage: .venv/bin/python benchmark.py --output benchmark-results.json

Quality is measured using the same unweighted BM25 scorer for each tokenizer,
not the launcher's production ranking. Ambiguous queries are excluded by default.
Speed uses warmed, sequential single-query encoding, excluding normalization,
model loading and indexing. JSON includes per-query and per-category results.
"""

import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import platform
import statistics
import time
import unicodedata

import sentencepiece as spm

BASE = Path(__file__).resolve().parent
FIELDS = ('name', 'generic_name', 'executable', 'id', 'keywords',
          'categories', 'description')


def normalize(text):
    return unicodedata.normalize('NFKC', text).casefold().strip()


def load_data(applications_path, queries_path, include_ambiguous=False):
    applications = json.loads(applications_path.read_text(encoding='utf-8'))
    documents = {}
    for app in applications:
        app_id = app['id']
        if not isinstance(app_id, str) or not app_id or app_id in documents:
            raise ValueError(f'Invalid or duplicate application ID: {app_id!r}')
        fields = []
        for key in FIELDS:
            value = app.get(key, [])
            values = [value] if isinstance(value, str) else value
            if isinstance(values, list):
                fields.extend(normalize(v) for v in values if isinstance(v, str) and v.strip())
        documents[app_id] = fields
    if not documents:
        raise ValueError('Application catalog is empty')

    grouped = {}
    ambiguous = set()
    unknown_ids = set()
    for number, line in enumerate(queries_path.read_text(encoding='utf-8').splitlines(), 1):
        if not line.strip():
            continue
        record = json.loads(line)
        if record.get('event') == 'completed':
            continue
        if not isinstance(record.get('query'), str):
            raise ValueError(f'Query line {number}: expected a query string')
        query = normalize(record['query'])
        if not query:
            continue
        if record.get('ambiguous', False):
            ambiguous.add(query)
        relevant = record.get('relevant_ids')
        if not isinstance(relevant, list) or not all(isinstance(v, str) for v in relevant):
            raise ValueError(f'Query line {number}: expected relevant_ids list of strings')
        unknown_ids.update(set(relevant) - documents.keys())
        entry = grouped.setdefault(query, {'query': query, 'relevant_ids': set(), 'types': set()})
        entry['relevant_ids'].update(set(relevant) & documents.keys())
        entry['types'].add(record.get('type', 'unknown'))
    queries = [entry for q, entry in grouped.items()
               if entry['relevant_ids'] and (include_ambiguous or q not in ambiguous)]
    if not queries:
        raise ValueError('No evaluable queries remain after filtering')
    return documents, queries, {
        'applications': len(documents), 'queries': len(queries),
        'excluded_ambiguous': 0 if include_ambiguous else len(ambiguous),
        'unknown_relevant_ids': sorted(unknown_ids),
    }


class BM25:
    """Fixed k1=1.2, b=0.75; token IDs are terms, fields share one document."""

    def __init__(self, documents):
        self.postings = defaultdict(list)
        lengths = {key: len(tokens) for key, tokens in documents.items()}
        average = statistics.mean(lengths.values()) or 1
        for key, tokens in documents.items():
            for token, count in Counter(tokens).items():
                norm = 1.2 * (0.25 + 0.75 * lengths[key] / average)
                self.postings[token].append((key, count * 2.2 / (count + norm)))
        self.idf = {token: math.log(1 + (len(documents) - len(rows) + 0.5) / (len(rows) + 0.5))
                    for token, rows in self.postings.items()}

    def rank(self, tokens):
        scores = defaultdict(float)
        for token in set(tokens):
            for key, weight in self.postings.get(token, ()):
                scores[key] += self.idf[token] * weight
        # No-overlap documents are not retrieved; ties use application ID.
        return sorted(scores, key=lambda key: (-scores[key], key))


def quality(ranking, relevant, k):
    hits = [index + 1 for index, key in enumerate(ranking) if key in relevant]
    dcg = sum(1 / math.log2(rank + 1) for rank in hits if rank <= k)
    ideal = sum(1 / math.log2(rank + 1) for rank in range(1, min(k, len(relevant)) + 1))
    return {'top1': float(bool(ranking) and ranking[0] in relevant),
            'mrr': 1 / hits[0] if hits else 0.0,
            f'recall@{k}': sum(rank <= k for rank in hits) / len(relevant),
            f'ndcg@{k}': dcg / ideal}


def average_metrics(rows):
    return {key: statistics.mean(row[key] for row in rows) for key in rows[0]}


def benchmark(path, documents, queries, repeats, min_seconds, k):
    start = time.perf_counter()
    processor = spm.SentencePieceProcessor(model_file=str(path))
    load_ms = (time.perf_counter() - start) * 1000
    encode = processor.encode
    start = time.perf_counter()
    encoded_docs = {key: [token for field in fields for token in encode(field)]
                    for key, fields in documents.items()}
    index = BM25(encoded_docs)
    index_ms = (time.perf_counter() - start) * 1000
    texts = [q['query'] for q in queries]
    encoded = [encode(text) for text in texts]
    # Warm up and calibrate a batch large enough for stable throughput timing.
    loops = 1
    while True:
        start = time.perf_counter()
        for _ in range(loops):
            for text in texts:
                encode(text)
        elapsed = time.perf_counter() - start
        if elapsed >= min_seconds:
            break
        loops *= 2
    throughputs = []
    for _ in range(repeats):
        start = time.perf_counter()
        for _ in range(loops):
            for text in texts:
                encode(text)
        throughputs.append(len(texts) * loops / (time.perf_counter() - start))
    latencies = []
    for _ in range(repeats):
        for text in texts:
            start = time.perf_counter_ns()
            encode(text)
            latencies.append((time.perf_counter_ns() - start) / 1000)
    latencies.sort()
    rows = []
    categories = defaultdict(list)
    for query, tokens in zip(queries, encoded):
        ranking = index.rank(tokens)
        metrics = quality(ranking, query['relevant_ids'], k)
        rows.append({'query': query['query'], 'relevant_ids': sorted(query['relevant_ids']),
                     'types': sorted(query['types']), 'top_ids': ranking[:k], **metrics})
        for category in query['types']:
            categories[category].append(metrics)
    all_tokens = [token for tokens in encoded for token in tokens]
    total = len(all_tokens) or 1
    qps = statistics.median(throughputs)
    return {
        'model': path.name, 'path': str(path.resolve()),
        'vocab_size': processor.get_piece_size(), 'model_bytes': path.stat().st_size,
        'load_ms': load_ms, 'index_ms': index_ms,
        'quality': average_metrics([quality(index.rank(t), q['relevant_ids'], k)
                                    for q, t in zip(queries, encoded)]),
        'by_type': {key: {'count': len(values), **average_metrics(values)}
                    for key, values in sorted(categories.items())},
        'encoding': {'queries_per_second': qps, 'qps_trials': throughputs,
                     'utf8_mib_per_second': qps * statistics.mean(len(t.encode('utf-8')) for t in texts) / 2**20,
                     'latency_p50_us': statistics.median(latencies),
                     'latency_p95_us': latencies[math.ceil(0.95 * len(latencies)) - 1],
                     'tokens_per_query': len(all_tokens) / len(queries),
                     'unknown_token_fraction': sum(t == processor.unk_id() for t in all_tokens) / total,
                     'byte_token_fraction': sum(processor.is_byte(t) for t in all_tokens) / total,
                     'loops_per_trial': loops},
        'queries': rows,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--models', type=Path, nargs='+', help='Explicit .model files (default: models/*.model)')
    parser.add_argument('--applications', type=Path, default=BASE / 'data/applications.json')
    parser.add_argument('--queries', type=Path, default=BASE / 'queries_llm.jsonl')
    parser.add_argument('--include-ambiguous', action='store_true')
    parser.add_argument('--repeats', type=int, default=5)
    parser.add_argument('--min-seconds', type=float, default=0.1, help='Minimum calibrated encoding trial duration')
    parser.add_argument('--k', type=int, default=5)
    parser.add_argument('--output', type=Path, help='Optional detailed JSON report')
    args = parser.parse_args()
    if args.repeats < 1 or args.k < 1 or not math.isfinite(args.min_seconds) or args.min_seconds <= 0:
        parser.error('repeats, k and min-seconds must be positive')
    paths = sorted(set(args.models or (BASE / 'models').glob('*.model')))
    if not paths:
        parser.error('No .model files found')
    try:
        documents, queries, dataset = load_data(args.applications, args.queries, args.include_ambiguous)
        print(f"Applications: {len(documents)} | Queries: {len(queries)} | Excluded ambiguous: {dataset['excluded_ambiguous']}", flush=True)
        if len(documents) <= args.k:
            print('Warning: tiny catalog; top-k metrics are weak evidence of search quality.')
        if dataset['unknown_relevant_ids']:
            print(f"Warning: ignored missing application IDs: {dataset['unknown_relevant_ids']}")
        print(f"{'Model':24} {'Top1':>7} {'MRR':>7} {'R@'+str(args.k):>7} {'nDCG':>7} {'queries/s':>12} {'p95 us':>9} {'tok/query':>10}", flush=True)
        results = []
        for path in paths:
            result = benchmark(path, documents, queries, args.repeats, args.min_seconds, args.k)
            results.append(result)
            q, s = result['quality'], result['encoding']
            print(f"{path.name:24} {q['top1']:7.3f} {q['mrr']:7.3f} {q[f'recall@{args.k}']:7.3f} {q[f'ndcg@{args.k}']:7.3f} {s['queries_per_second']:12,.0f} {s['latency_p95_us']:9.2f} {s['tokens_per_query']:10.2f}", flush=True)
        if args.output:
            report = {'dataset': dataset, 'configuration': {
                'scorer': 'BM25', 'k1': 1.2, 'b': 0.75, 'k': args.k,
                'include_ambiguous': args.include_ambiguous, 'repeats': args.repeats,
                'min_seconds': args.min_seconds, 'applications': str(args.applications.resolve()),
                'queries': str(args.queries.resolve())},
                'environment': {'python': platform.python_version(), 'platform': platform.platform(),
                                'sentencepiece': spm.__version__}, 'results': results}
            args.output.write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    except (OSError, ValueError, RuntimeError, KeyError, TypeError) as error:
        parser.exit(1, f'benchmark: {error}\n')


if __name__ == '__main__':
    main()
