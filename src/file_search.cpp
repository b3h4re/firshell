#include "file_search.hpp"
#include "field_priority.hpp"

#include <algorithm>
#include <cstddef>
#include <cmath>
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
    std::variant<CompBool, CompFloat> toUse = CompBool(nullptr);

    switch (alg) {
        case SearchAlgorithms::FirChoice:
            return firChoiceSearch(query);
        case SearchAlgorithms::Tokenizer: return tokenizerSearch(query);
        case SearchAlgorithms::Exact: { toUse = AppSearcher::exact; break; }
        case SearchAlgorithms::SubString: { toUse = &AppSearcher::substring; break; }
        case SearchAlgorithms::ApproximateSubsequenceMatching: { toUse = &AppSearcher::subsequence; break; }
        case SearchAlgorithms::Levenshtein: { toUse = &AppSearcher::levenshtein; break; }
    }

    std::string safeQuery = safeString(query);

    return matchVar(safeQuery, toUse);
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
    if (tokenizerModelReady_) return;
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
        for (const auto* field : {&app.name, &app.genericName, &app.executable,
                                  &app.id, &app.description}) {
            add(*field);
        }
        for (const auto& keyword : app.keywords) add(keyword);
        for (const auto& category : app.categories) add(category);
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
        const double idf = std::log1p((apps_.size() - postings.size() + 0.5) /
                                     (postings.size() + 0.5));
        for (auto& [weight, index] : postings) weight *= idf;
    }
    tokenizerReady_ = true;
}

std::vector<std::pair<float, int>> AppSearcher::tokenizerSearch(const std::string& query) {
    std::vector<std::pair<float, int>> results;
    if (query.empty()) return results;
    if (!tokenizerReady_) indexTokens();
    const auto tokens = tokenize(query);
    const std::unordered_set<int> uniqueTokens(tokens.begin(), tokens.end());
    std::vector<float> scores(apps_.size(), 0.0f);
    for (int token : uniqueTokens) {
        const auto it = tokenPostings_.find(token);
        if (it == tokenPostings_.end()) continue;
        for (const auto& [weight, index] : it->second) scores[index] += weight;
    }
    for (std::size_t i = 0; i < scores.size(); ++i) {
        if (scores[i] > 0) results.emplace_back(scores[i], i);
    }
    std::sort(results.begin(), results.end(), [this](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : apps_[a.second].id < apps_[b.second].id;
    });
    return results;
}

float AppSearcher::levenshtein(const std::string& s1, const std::string& s2) {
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
            current[j] = std::min({previous[j] + 1, current[j - 1] + 1,
                                   previous[j - 1] + cost});
        }
        previous.swap(current);
    }

    return static_cast<float>(previous[m]);
}


void AppSearcher::cacheFirChoice() {
    loadTokenizer();
    std::vector<FirChoiceApplication> cache;
    cache.reserve(apps_.size());
    const auto makeField = [this](std::string text, float weight = 0.0f) {
        const auto tokens = tokenize(text);
        return FirChoiceField{std::move(text), {tokens.begin(), tokens.end()}, weight};
    };
    for (const auto& app : apps_) {
        FirChoiceApplication cached;
        for (const auto& [field, ref] : ApplicationMetadata::mapping) {
            const auto& value = app.*ref;
            if (value.empty()) continue;
            float weight = PriorityTable::get(field);
            if (field == "genericName") weight = 8.0f;
            if (field == "description") weight = 3.0f;
            cached.fields.push_back(makeField(safeString(value), weight));
        }
        // These are already normalized when application metadata is loaded.
        for (const auto& keyword : app.keywords) cached.keywords.push_back(makeField(keyword));
        for (const auto& category : app.categories) cached.categories.push_back(makeField(category));
        cache.push_back(std::move(cached));
    }
    firChoiceCache_ = std::move(cache);
    firChoiceReady_ = true;
}

std::vector<std::pair<float, int>> AppSearcher::firChoiceSearch(const std::string& query) {
    std::vector<std::pair<float, int>> results(apps_.size(), {0.0f, 0});
    for (std::size_t i = 0; i < apps_.size(); ++i) results[i].second = i;
    if (query.empty()) return results;
    if (!firChoiceReady_) cacheFirChoice();
    const auto text = safeString(query);
    const auto tokens = tokenize(text);
    const std::unordered_set<int> queryTokens(tokens.begin(), tokens.end());
    for (std::size_t i = 0; i < firChoiceCache_.size(); ++i) {
        const auto& app = firChoiceCache_[i];
        auto& score = results[i].first;
        for (const auto& field : app.fields) {
            score += field.weight * firchoice(field, text, queryTokens);
        }
        float bestKeyword = 0.0f;
        float bestCategory = 0.0f;
        for (const auto& field : app.keywords) {
            bestKeyword = std::max(bestKeyword, firchoice(field, text, queryTokens));
        }
        for (const auto& field : app.categories) {
            bestCategory = std::max(bestCategory, firchoice(field, text, queryTokens));
        }
        score += 8.0f * bestKeyword + 6.0f * bestCategory;
    }
    std::sort(results.begin(), results.end(), [](const auto& a, const auto& b) {
        return a.first > b.first;
    });
    return results;
}

float AppSearcher::firchoice(const FirChoiceField& field, const std::string& query,
                            const std::unordered_set<int>& querySet) {
    const auto& s = field.text;
    if (s.empty() || query.empty()) return 0.0f;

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
            lcs[j] = longer[i - 1] == shorter[j - 1]
                ? diagonal + 1 : std::max(lcs[j], lcs[j - 1]);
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
    return (lcsWeight * lcsScore + tokenizerWeight * tokenScore
        + levenshteinWeight * levenshteinScore)
        / (lcsWeight + tokenizerWeight + levenshteinWeight);
}

std::vector<std::pair<float, int>> AppSearcher::matchVar(const std::string& s, CompVariant comp) {
    if (std::holds_alternative<CompBool>(comp)) {
        return match(s, std::get<CompBool>(comp));
    }
    if (std::holds_alternative<CompFloat>(comp)) {
        return match(s, std::get<CompFloat>(comp));
    }

    throw std::invalid_argument("Unimplemented variant");
}

std::vector<std::pair<float, int>> AppSearcher::match(const std::string& s, CompFloat matchFunc) {
    return matchScores(s, matchFunc, false);
}

std::vector<std::pair<float, int>> AppSearcher::matchScores(
    const std::string& s,
    const std::function<float(const std::string&, const std::string&)>& matchFunc,
    bool similarity) {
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
            if (value.empty()) {
                continue;
            }

            float dist = matchFunc(safeString(value), s);
            // FirChoice must recognize an app's purpose as well as its name.
            float weight = PriorityTable::get(field);
            if (similarity && field == "genericName") weight = 8.0f;
            if (similarity && field == "description") weight = 3.0f;
            prio += weight * (similarity ? dist : 1.0f / dist);
        }

        float nKeywords = static_cast<float>(a.keywords.size());
        float bestKeyword = 0.0f;
        float bestCategory = 0.0f;

        for (auto& key : a.keywords) {
            const float score = matchFunc(key, s);
            if (similarity) {
                bestKeyword = std::max(bestKeyword, score);
                continue;
            }
            prio += PriorityTable::get("keywords") / nKeywords
                * (similarity ? score : 1.0f / (1.0f + score));
        }

        float nCategories = static_cast<float>(a.categories.size());

        for (auto& cat : a.categories) {
            const float score = matchFunc(cat, s);
            if (similarity) {
                bestCategory = std::max(bestCategory, score);
                continue;
            }
            prio += PriorityTable::get("categories") / nCategories
                * (similarity ? score : 1.0f / (1.0f + score));
        }
        if (similarity) {
            // Extra unrelated tags should not dilute a strong purpose match.
            prio += 8.0f * bestKeyword + 6.0f * bestCategory;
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


std::vector<std::pair<float, int>> AppSearcher::match(const std::string& s, CompBool matchFunc) {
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
