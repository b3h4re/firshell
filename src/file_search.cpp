#include "file_search.hpp"
#include "field_priority.hpp"

#include <algorithm>
#include <cstddef>
#include <cmath>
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

double M(std::size_t j, std::size_t l, const std::string& s1, const std::string& s2) {
    if (s1.data()[j] == s2.data()[l+1]) {
        return 1.0;
    }
    return 0.0;
}

double C(std::size_t i, std::size_t j) {
    return i + 1 == j ? 1.0 : 0.0;
}

double boundary(const std::string& s, std::size_t i) {
    if (i == 0) {
        return 1.0;
    }
    for (char c : SEPARATOR_SYMBOLS) {
        if (c == s.data()[i-1]) {
            return 1.0;
        }
    }
    return 0.0;
}

double B(std::size_t j, std::size_t l, const std::string& s1, const std::string& s2) {
    return M(j, l, s1, s2) * boundary(s1, j) * boundary(s2, l+1);
}

double G(int64_t i, int64_t j) {
    return static_cast<double>(std::abs(i - j) - 1);
}

double P(std::size_t i, std::size_t j, std::size_t l, const std::string& s1, const std::string& s2) {
    std::size_t numMismatch = (s1.data()[i] == s2.data()[l] ? 1 : 0) + (s1.data()[j] == s2.data()[l+1] ? 1 : 0);

    double similarity = std::pow(1 - static_cast<double>(numMismatch) / 4.0, FzfConstants::Q);

    const double C1 = std::pow(0.5, FzfConstants::Q);

    double normSim = (similarity - C1) / (1 - C1);
    return std::clamp(normSim, 0.0, 1.0);
}

double R(int64_t i, int64_t j) {
    return static_cast<double>(std::max((int64_t)0, i - j));
}


double weight(std::size_t i, std::size_t j, std::size_t l, const std::string& s1, const std::string& s2) {
    return FzfConstants::ALPHA * M(j, l, s1, s2) + FzfConstants::BETA * C(i, j) + FzfConstants::GAMMA * B(j, l, s1, s2) -
            FzfConstants::LAMBDA * G(i, j) + FzfConstants::ETA * P(i, j, l, s1, s2) - FzfConstants::RHO * R(i, j);
}


}


float AppSearcher::scoreFuzzyV1(const std::string& s, const std::string& query) {
    if (s.empty() || query.empty()) {
        return -1.0f;
    }

    const auto& longer = s.size() >= query.size() ? s : query;
    const auto& shorter = s.size() >= query.size() ? query : s;

    const std::size_t n = longer.size();
    const std::size_t m = shorter.size();


    double bestScore = -std::numeric_limits<double>::infinity();

    for (std::size_t start = 0; start < n; ++start) {

        std::vector<bool> visited(n, false);

        visited[start] = true;


        const double initialMatch = longer[start] == shorter[0] ? 1.0 : 0.0;

        const double initialBoundary = initialMatch * boundary(longer, start) * boundary(shorter, 0);

        double totalScore = FzfConstants::ALPHA * initialMatch + FzfConstants::GAMMA * initialBoundary;

        std::size_t current = start;

        for (std::size_t l = 0; l + 1 < m; ++l) {

            double maxWeight = -std::numeric_limits<double>::infinity();

            std::size_t next = n;

            for (std::size_t j = 0; j < n; ++j) {

                if (visited[j]) {
                    continue;
                }

                const double candidateWeight =
                    weight(current, j, l, longer, shorter);

                if (candidateWeight > maxWeight) {
                    maxWeight = candidateWeight;
                    next = j;
                }
            }

            if (next == n) {
                break;
            }

            totalScore += maxWeight;

            visited[next] = true;
            current = next;
        }

        bestScore = std::max(bestScore, totalScore);
    }
    

    return static_cast<float>(bestScore / static_cast<double>(query.size()));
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
