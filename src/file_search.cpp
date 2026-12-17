#include "file_search.hpp"
#include "keyboard.hpp"
#include "field_priority.hpp"

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <limits>
#include <cctype>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <gio/gio.h>
#include <gio/gdesktopappinfo.h>
#include <glib.h>
#include <stdexcept>
#include <variant>
#include <vector>

namespace firshell {


AppSearcher::AppSearcher() {
    getApplications();
}

void AppSearcher::getApplications() {
    firChoiceCache_.clear();
    firChoiceReady_ = false;
    tokenPostings_.clear();
    tokenizerReady_ = false;
    apps_.clear();
    apps_.resize(0);

    GList* appsList = g_app_info_get_all();


    for (GList* item = appsList; item; item = item->next) {
        GAppInfo* info = G_APP_INFO(item->data);

        if (!g_app_info_should_show(info)) {
            continue;
        }
        ApplicationMetadata app;

        
        app.description = safeString(g_app_info_get_description(info));
        const char* id = g_app_info_get_id(info);
        if (!id) {
            continue;
        }
        app.id = id;
        app.name = g_app_info_get_name(info);
        app.executable = safeString(g_app_info_get_executable(info));
        app.commandLine = safeString(g_app_info_get_commandline(info));

        

        GIcon* icon = g_app_info_get_icon(info);

        if (icon) {
            char* str = g_icon_to_string(icon);
            if (str) {
                app.icon = str;
            }
            g_free(str);
        }

        if (G_IS_DESKTOP_APP_INFO(info)) {
            auto* desktop = G_DESKTOP_APP_INFO(info);

            app.genericName = safeString(
                g_desktop_app_info_get_generic_name(desktop)
            );

            auto keywords = g_desktop_app_info_get_keywords(desktop);

            if (keywords) {
                for (int i = 0; keywords[i]; ++i) {
                    app.keywords.emplace_back(safeString(keywords[i]));
                }
            }

            auto categories = g_desktop_app_info_get_categories(desktop);
            if (categories) {
                gchar** tokens = g_strsplit(categories, ";", -1);


                for (int i = 0; tokens[i]; ++i) {
                    app.categories.emplace_back(safeString(tokens[i]));
                }

                g_strfreev(tokens);
            }
        }

        apps_.push_back(std::move(app));
    }

    g_list_free_full(appsList, g_object_unref);
}

std::string AppSearcher::safeString(const char* str) {
    if (!str) {
        return "";
    }
    std::string res{str};

    std::transform(res.begin(), res.end(), res.begin(),
            [](unsigned char c) {
                return std::tolower(c);
            });

    return res;
}

std::string AppSearcher::safeString(const std::string& str) {
    if (str.empty()) {
        return "";
    }

    std::string res{str};

    std::transform(res.begin(), res.end(), res.begin(),
            [](unsigned char c) {
                return std::tolower(c);
            });

    return res;
}


std::vector<std::pair<float, int>> AppSearcher::searchApp(const std::string& query, SearchAlgorithms alg) {
    CompVariant matcher;

    switch (alg) {
        case SearchAlgorithms::Exact: { matcher = exact; break; }
        case SearchAlgorithms::SubString: { matcher = substring; break; }
        case SearchAlgorithms::ApproximateSubsequenceMatching: { matcher = subsequence; break; }
        case SearchAlgorithms::Levenshtein: { matcher = levenshtein; break; }
        case SearchAlgorithms::FirChoice: { matcher = firchoice; break; }
        case SearchAlgorithms::Tokenizer: { matcher = IndexedSearch{}; break; }
        case SearchAlgorithms::FuzzyvV1: { matcher = scoreFuzzyV1; break; }
        default:
            throw std::invalid_argument("Unknown search method");
    }
    return matchVar(query, matcher);
}

std::vector<int> AppSearcher::tokenize(const std::string& text) const {
    // Match the benchmark's Unicode NFKC + case-fold normalization.
    gchar* normalized = g_utf8_normalize(text.c_str(), -1, G_NORMALIZE_NFKC);

    if (!normalized) {
        return {};
    }

    gchar* folded = g_utf8_casefold(normalized, -1);
    g_free(normalized);
    std::vector<int> tokens;
    const auto status = tokenizer_.Encode(folded, &tokens);
    g_free(folded);

    if (!status.ok()) {
        throw std::runtime_error("Tokenizer encoding failed: " + status.ToString());
    }

    tokens.erase(std::remove(tokens.begin(), tokens.end(), tokenizer_.unk_id()), tokens.end());

    return tokens;
}

void AppSearcher::loadTokenizer() {
    if (tokenizerModelReady_) {
        return;
    }

    auto status = tokenizer_.Load(FIR_TOKENIZER_MODEL);

    if (!status.ok()) {
        status = tokenizer_.Load(FIR_TOKENIZER_SOURCE_MODEL);
    }

    if (!status.ok()) {
        throw std::runtime_error("Cannot load fir-token-1 tokenizer: " + status.ToString());
    }

    tokenizerModelReady_ = true;
}

void AppSearcher::indexTokens() {
    loadTokenizer();
    std::vector<std::unordered_map<int, int>> counts(apps_.size());
    std::vector<std::size_t> lengths(apps_.size());
    double totalLength = 0;


    for (std::size_t i = 0; i < apps_.size(); ++i) {
        const auto add = [&](const std::string& text) {
            for (int token : tokenize(text)) {
                ++counts[i][token];
                ++lengths[i];
            }
        };

        const auto& app = apps_[i];
        for (const auto* field : {&app.name, &app.genericName, &app.executable, &app.id, &app.description}) {
            add(*field);
        }
        for (const auto& keyword : app.keywords) {
            add(keyword);
        }
        for (const auto& category : app.categories) {
            add(category);
        }
        totalLength += lengths[i];
    }

    const double average = totalLength > 0 ? totalLength / apps_.size() : 1.0;
    tokenPostings_.clear();

    for (std::size_t i = 0; i < apps_.size(); ++i) {
        const double norm = 1.2 * (0.25 + 0.75 * lengths[i] / average);
        for (const auto& [token, count] : counts[i]) {
            tokenPostings_[token].emplace_back(count * 2.2 / (count + norm), i);
        }
    }

    for (auto& [token, postings] : tokenPostings_) {
        const double idf = std::log1p((apps_.size() - postings.size() + 0.5) / (postings.size() + 0.5));
        for (auto& [weight, index] : postings) {
            weight *= idf;
        }
    }

    tokenizerReady_ = true;
}

std::vector<std::pair<float, int>> AppSearcher::match(const std::string& query, IndexedSearch) {
    std::vector<std::pair<float, int>> results;

    if (query.empty()) {
        return results;
    }
    if (!tokenizerReady_) {
        indexTokens();
    }
    const auto tokens = tokenize(query);
    const std::unordered_set<int> uniqueTokens(tokens.begin(), tokens.end());
    std::vector<float> scores(apps_.size(), 0.0f);

    for (int token : uniqueTokens) {
        const auto it = tokenPostings_.find(token);
        if (it == tokenPostings_.end()) {
            continue;
        }
        for (const auto& [weight, index] : it->second) {
            scores[index] += weight;
        }
    }
    for (std::size_t i = 0; i < scores.size(); ++i) {
        if (scores[i] > 0) results.emplace_back(scores[i], i);
    }
    std::sort(results.begin(), results.end(), [this](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : apps_[a.second].id < apps_[b.second].id;
    });

    return results;
}

namespace {

using Text = std::u32string;

// Decode UTF-8 once per field. Python's len() counts Unicode code points.
Text decode(const std::string& s) {
    glong count = 0;
    auto* raw = g_utf8_to_ucs4(s.data(), static_cast<glong>(s.size()),
                              nullptr, &count, nullptr);
    if (!raw) return {};
    Text result;
    result.reserve(static_cast<std::size_t>(count));
    for (glong k = 0; k < count; ++k) result.push_back(static_cast<char32_t>(raw[k]));
    g_free(raw);
    return result;
}

Text normalized(const std::string& s, bool casefold) {
    gchar* raw = casefold ? g_utf8_casefold(s.data(), static_cast<gssize>(s.size()))
                          : g_utf8_strdown(s.data(), static_cast<gssize>(s.size()));
    if (!raw) return {};
    auto result = decode(raw);
    g_free(raw);
    return result;
}

bool boundary(const Text& s, std::size_t i) {
    if (i == 0) return true;
    for (char c : SEPARATOR_SYMBOLS) if (s[i-1] == static_cast<char32_t>(c)) return true;
    return false;
}

// Python prefix_coverage: lowercase query, keep alphanumerics; split candidate
// into alphanumeric runs. GLib and Python may differ for rare Unicode cases.
bool alnum(char32_t c) {
    return g_unichar_isalnum(static_cast<gunichar>(c));
}

double prefixCoverage(const std::string& candidate, const std::string& query) {
    auto q = normalized(query, false);
    q.erase(std::remove_if(q.begin(), q.end(), [](char32_t c){ return !alnum(c); }), q.end());
    if (q.empty()) return 0.0;
    const auto d = normalized(candidate, false);
    std::size_t best = 0;
    for (std::size_t i = 0; i < d.size();) {
        if (!alnum(d[i])) { ++i; continue; }
        const auto begin = i;
        while (i < d.size() && alnum(d[i])) ++i;
        std::size_t k = 0;
        while (k < q.size() && k < i-begin && d[begin+k] == q[k]) ++k;
        best = std::max(best, k);
    }
    return best >= FzfConstants::MIN_PREFIX_CHARS ? static_cast<double>(best)/q.size() : 0.0;
}

// Boundary-prefix Levenshtein, exactly the two-row recurrence in v4.
double editSimilarity(const std::string& candidate, const std::string& query) {
    const auto d = normalized(candidate, true), q = normalized(query, true);
    if (q.empty()) return 0.0;
    const std::size_t n = d.size(), m = q.size();
    std::vector<std::size_t> prev(n+1), cur(n+1);
    for (std::size_t j=1; j<=n; ++j)
        prev[j] = j<n && boundary(d,j) ? 0 : prev[j-1]+1;
    for (std::size_t i=1; i<=m; ++i) {
        cur[0]=i;
        for (std::size_t j=1; j<=n; ++j) {
            const std::size_t cost = q[i-1]!=d[j-1];
            cur[j]=std::min({prev[j]+1, cur[j-1]+1, prev[j-1]+cost});
        }
        prev.swap(cur);
    }
    return 1.0-static_cast<double>(*std::min_element(prev.begin(),prev.end()))/m;
}

// Score a pair using precomputed per-character similarities. The path remains
// greedy and the strict comparison preserves the lowest-index tie break.
double greedyAlignment(const Text& longer, const Text& shorter) {
    using F = FzfConstants;
    const auto n=longer.size(), m=shorter.size();
    static constexpr KeyboardLut lut(
        F::SIGMA_PX, F::SAME_KEY_FACTOR, F::CROSS_SCRIPT_FACTOR
    );
    std::vector<double> matches(m*n);
    std::vector<unsigned char> longBoundary(n), shortBoundary(m), visited(n);
    for (std::size_t j=0; j<n; ++j) longBoundary[j]=boundary(longer,j);
    for (std::size_t l=0; l<m; ++l) {
        shortBoundary[l]=boundary(shorter,l);
        for (std::size_t j=0; j<n; ++j) matches[l*n+j]=lut.get(longer[j],shorter[l]);
    }
    const double baseline=std::pow(0.5,F::Q), denom=1.0-baseline;
    double best=-std::numeric_limits<double>::infinity();
    for (std::size_t start=0; start<n; ++start) {
        std::fill(visited.begin(),visited.end(),0);
        visited[start]=1;
        const double first=matches[start];
        double total=F::ALPHA*first+F::GAMMA*first*longBoundary[start]*shortBoundary[0];
        std::size_t i=start;
        for (std::size_t l=0; l+1<m; ++l) {
            const double u=matches[l*n+i];
            double bestW=-std::numeric_limits<double>::infinity();
            std::size_t next=n;
            for (std::size_t j=0; j<n; ++j) {
                if (visited[j]) continue;
                const double v=matches[(l+1)*n+j];
                const double product=u*v;
                const double C=(j>i && j-i==1) ? product : 0.0;
                const double B=v*longBoundary[j]*shortBoundary[l+1];
                const double G=static_cast<double>((i>j ? i-j : j-i)-1);
                const double R=i>j ? static_cast<double>(i-j) : 0.0;
                const double P=std::clamp((std::pow(0.5+0.25*(u+v),F::Q)-baseline)/denom,0.0,1.0);
                const double T=(i>j && i-j==1 && longer[i]!=longer[j] && shorter[l]!=shorter[l+1]) ? product : 0.0;
                const double w=F::ALPHA*v+F::BETA*C+F::GAMMA*B-F::LAMBDA*G+F::ETA*P-F::RHO*R+F::TAU*T;
                if (w>bestW) { bestW=w; next=j; }
            }
            if (next==n) throw std::logic_error("No unvisited fuzzy vertex");
            total+=bestW; visited[next]=1; i=next;
        }
        best=std::max(best,total);
    }
    return best;
}

} // namespace

float AppSearcher::scoreFuzzyV1(const std::string& s, const std::string& query) {
    using F = FzfConstants;
    const auto d=decode(s), q=decode(query);
    if (d.empty() || q.empty()) return -1.0f;
    const auto& longer=d.size()>=q.size() ? d : q;
    const auto& shorter=d.size()>=q.size() ? q : d;
    const double alignment=greedyAlignment(longer,shorter)/q.size();
    return static_cast<float>(alignment+F::KAPPA*prefixCoverage(s,query)+F::XI_EDIT*editSimilarity(s,query));
}

std::vector<std::pair<float, int>> AppSearcher::match(const std::string& query, CompScore score) {
    const auto s = safeString(query);
    std::vector<std::pair<float, int>> res(apps_.size(), {0.0f, 0});
    for (size_t i = 0; i < apps_.size(); ++i) {
        res[i].second = i;
    }
    if (s.empty()) {
        return res;
    }


    for (size_t i = 0; i < apps_.size(); ++i) {
        auto& a = apps_[i];
        float& prio = res[i].first;

        for (auto& [field, ref] : ApplicationMetadata::mapping) {
            const auto& value = a.*ref;
            if (value.empty()) {
                continue;
            }

            prio += PriorityTable::get(field) * score(safeString(value), s);
        }

        for (const auto& keyword : a.keywords) {
            prio += PriorityTable::get("keywords") / a.keywords.size() * score(safeString(keyword), s);
        }
        for (const auto& category : a.categories) {
            prio += PriorityTable::get("categories") / a.categories.size() * score(safeString(category), s);
        }
    }

    auto pairCompair = [](std::pair<float, int> a, std::pair<float, int> b) {
        return a.first > b.first;
    };

    std::sort(res.begin(), res.end(), pairCompair);

    return res;

}

float AppSearcher::levenshtein(const std::string& s1, const std::string& s2, int flag) {
    if (s1.empty() || s2.empty()) {
        return static_cast<float>(s1.size() + s2.size());
    }
    const auto& longer = s1.size() >= s2.size() ? s1 : s2;
    const auto& shorter = s1.size() >= s2.size() ? s2 : s1;
    const std::size_t m = shorter.size();

    // Retain scratch capacity between comparisons without sharing it across threads.
    thread_local std::vector<std::size_t> previous;
    thread_local std::vector<std::size_t> current;
    previous.resize(m + 1);
    current.resize(m + 1);
    for (std::size_t j = 0; j <= m; ++j) previous[j] = j;

    for (std::size_t i = 1; i <= longer.size(); ++i) {
        current[0] = i;
        for (std::size_t j = 1; j <= m; ++j) {
            const std::size_t cost = longer[i - 1] == shorter[j - 1] ? 0 : 1;
            current[j] = std::min({previous[j] + 1, current[j - 1] + 1, previous[j - 1] + cost});
        }
        previous.swap(current);
    }

    return static_cast<float>(previous[m]);
}


void AppSearcher::cacheFirChoice() {
    loadTokenizer();
    decltype(firChoiceCache_) cache;
    cache.reserve(apps_.size());

    const auto makeField = [this](std::string text, float weight) {
        const auto tokens = tokenize(text);
        return FirChoiceField{std::move(text), {tokens.begin(), tokens.end()}, weight};
    };

    for (const auto& app : apps_) {
        auto& fields = cache.emplace_back();

        for (const auto& [field, ref] : ApplicationMetadata::mapping) {
            const auto& value = app.*ref;
            if (value.empty()) {
                continue;
            }

            fields.push_back(makeField(safeString(value), PriorityTable::get(field)));
        }

        for (const auto& keyword : app.keywords) {
            fields.push_back(makeField(keyword, PriorityTable::get("keywords")));
        }

        for (const auto& category : app.categories) {
            fields.push_back(makeField(category, PriorityTable::get("categories")));
        }
    }

    firChoiceCache_ = std::move(cache);
    firChoiceReady_ = true;
}

std::vector<std::pair<float, int>> AppSearcher::match(const std::string& query, CompScoreToken score) {
    std::vector<std::pair<float, int>> results(apps_.size(), {0.0f, 0});

    for (std::size_t i = 0; i < apps_.size(); ++i) {
        results[i].second = i;
    }
    if (query.empty()) {
        return results;
    }
    if (!firChoiceReady_) {
        cacheFirChoice();
    }
    const auto text = safeString(query);
    const auto tokens = tokenize(text);
    const std::unordered_set<int> queryTokens(tokens.begin(), tokens.end());

    for (std::size_t i = 0; i < firChoiceCache_.size(); ++i) {
        auto& priority = results[i].first;
        for (const auto& field : firChoiceCache_[i]) {
            priority += score(field, text, queryTokens) * field.weight;
        }
    }
    std::sort(results.begin(), results.end(), [](const auto& a, const auto& b) {
        return a.first > b.first;
    });

    return results;
}

float AppSearcher::firchoice(const FirChoiceField& field, const std::string& query, const std::unordered_set<int>& querySet) {
    const auto& s = field.text;

    if (s.empty() || query.empty()) {
        return 0.0f;
    }

    const std::size_t n = s.size();
    const std::size_t m = query.size();
    const auto& longer = n >= m ? s : query;
    const auto& shorter = n >= m ? query : s;
    thread_local std::vector<std::size_t> lcs;
    lcs.assign(shorter.size() + 1, 0);

    for (std::size_t i = 1; i <= longer.size(); ++i) {
        std::size_t diagonal = 0;

        for (std::size_t j = 1; j <= shorter.size(); ++j) {
            const auto previous = lcs[j];
            lcs[j] = longer[i - 1] == shorter[j - 1] ? diagonal + 1 : std::max(lcs[j], lcs[j - 1]);
            diagonal = previous;
        }
    }
    // Query coverage retains the existing LCS metric, expressed as similarity.
    const float lcsScore = static_cast<float>(lcs[shorter.size()]) / m;
    const float levenshteinScore = 1.0f - levenshtein(s, query) / std::max(n, m);

    std::size_t overlap = 0;
    for (int token : querySet) overlap += field.tokens.count(token);
    const float tokenScore = querySet.empty() ? 0.0f
        : static_cast<float>(overlap) / querySet.size();

    // All components are in [0, 1]; larger scores are better.
    constexpr float lcsWeight = 1.0f / 2.0f;
    constexpr float tokenizerWeight = 1.0f;
    constexpr float levenshteinWeight = 1.0f / 3.0f;
    return (lcsWeight * lcsScore + tokenizerWeight * tokenScore + levenshteinWeight * levenshteinScore) / (lcsWeight + tokenizerWeight + levenshteinWeight);
}

std::vector<std::pair<float, int>> AppSearcher::matchVar(const std::string& query, CompVariant matcher) {
    return std::visit([&](auto method) { return match(query, method); }, matcher);
}

std::vector<std::pair<float, int>> AppSearcher::match(const std::string& query, CompDist distance) {
    const auto s = safeString(query);
    std::vector<std::pair<float, int>> res(apps_.size(), {0.0f, 0});
    for (size_t i = 0; i < apps_.size(); ++i) {
        res[i].second = i;
    }
    if (s.empty()) {
        return res;
    }


    for (size_t i = 0; i < apps_.size(); ++i) {
        auto& a = apps_[i];
        float& prio = res[i].first;

        for (auto& [field, ref] : ApplicationMetadata::mapping) {
            const auto& value = a.*ref;
            if (value.empty()) {
                continue;
            }

            prio += PriorityTable::get(field) / distance(safeString(value), s, 0);
        }

        for (const auto& keyword : a.keywords) {
            prio += PriorityTable::get("keywords") / a.keywords.size() / (1.0f + distance(keyword, s, 0));
        }
        for (const auto& category : a.categories) {
            prio += PriorityTable::get("categories") / a.categories.size() / (1.0f + distance(category, s, 0));
        }
    }

    auto pairCompair = [](std::pair<float, int> a, std::pair<float, int> b) {
        return a.first > b.first;
    };

    std::sort(res.begin(), res.end(), pairCompair);

    return res;
}


bool AppSearcher::exact(const std::string& s1, const std::string& s2) {
    if (s1.empty() || s2.empty()) {
        return true;
    }

    const size_t n = std::min(s1.size(), s2.size());

    for (size_t i = 0; i < n; ++i) {
        if (s1.data()[i] != s2.data()[i]) {
            return false;
        }
    }

    return true;
}

bool AppSearcher::substring(const std::string& s, const std::string& sub) {
    // fin
    if (s.empty() || sub.empty()) {
        return true;
    }

    if (sub.size() > s.size()) {
        return false;
    }

    int subStringMatch = 0;
    for (int i = 0; i < s.size(); ++i) {
        if (s.data()[i] == sub.data()[subStringMatch]) {
            subStringMatch++;
            if (subStringMatch >= sub.size()) {
                return true;
            }
        } else {
            subStringMatch = 0;
        }
    }

    return false;
}

bool AppSearcher::subsequence(const std::string& s, const std::string& seq) {
    // fin
    if (s.empty() || seq.empty()) {
        return true;
    }

    if (seq.size() > s.size()) {
        return false;
    }

    int subStringMatch = 0;
    for (int i = 0; i < s.size(); ++i) {
        if (s.data()[i] == seq.data()[subStringMatch]) {
            subStringMatch++;
            if (subStringMatch >= seq.size()) {
                return true;
            }
        }
    }

    return false;
}


std::vector<std::pair<float, int>> AppSearcher::match(const std::string& query, CompBool matchFunc) {
    const auto s = safeString(query);
    std::vector<std::pair<float, int>> res(apps_.size(), {0.0f, 0});
    for (size_t i = 0; i < apps_.size(); ++i) {
        res[i].second = i;
    }
    if (matchFunc == nullptr || s.empty()) {
        return res;
    }


    for (size_t i = 0; i < apps_.size(); ++i) {
        auto& a = apps_[i];
        float& prio = res[i].first;

        for (auto& [field, ref] : ApplicationMetadata::mapping) {
            const auto& value = a.*ref;
            if (!value.empty() && matchFunc(safeString(value), s)) {
                prio += PriorityTable::get(field);
            }
        }

        float nKeywords = static_cast<float>(a.keywords.size());

        for (auto& key : a.keywords) {
            if (matchFunc(key, s)) {
                prio += PriorityTable::get("keywords") / nKeywords;
            }
        }

        float nCategories = static_cast<float>(a.categories.size());

        for (auto& cat : a.categories) {
            if (matchFunc(cat, s)) {
                prio += PriorityTable::get("categories") / nCategories;
            }
        }
    }

    auto pairCompair = [](std::pair<float, int> a, std::pair<float, int> b) {
        return a.first > b.first;
    };

    std::sort(res.begin(), res.end(), pairCompair);

    return res;
}


}
