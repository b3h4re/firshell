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

void AppSearcher::indexTokens() {
    auto status = tokenizer_.Load(FIR_TOKENIZER_MODEL);
    if (!status.ok()) {
        status = tokenizer_.Load(FIR_TOKENIZER_SOURCE_MODEL);
    }
    if (!status.ok()) {
        throw std::runtime_error("Cannot load fir-token-1 tokenizer: " + status.ToString());
    }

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
    const int n = s1.size();
    const int m = s2.size();

    std::vector<std::vector<float>> distance(n + 1, std::vector<float>(m + 1));
    
    for  (int i = 0; i < n + 1; ++i) {
        distance[i][0] = static_cast<float>(i);
    }

    for  (int j = 0; j < m + 1; ++j) {
        distance[0][j] = static_cast<float>(j);
    }

    for (int i = 1; i < n + 1; ++i) {
        for (int j = 1; j < m + 1; ++j) {
            int cost = (s1.data()[i - 1] == s2.data()[j - 1]) ? 0 : 1;

            distance[i][j] = std::min({
                distance[i - 1][j] + 1,
                distance[i][j - 1] + 1,
                distance[i - 1][j - 1] + cost
            });

        }
    }

    return distance[n][m];
}


static float firchoice(const std::string& s, const std::string& match) {
    const int n = s.size();
    const int m = s.size();
    if (s.empty() || match.empty()) {
        return 0.0f;
    }

    std::vector<std::vector<float>> lcs(n + 1, std::vector<float>(m + 1, 0));
    for (int i = 1; i < n + 1; ++i) {
        for (int j = 1; j < m + 1; ++j) {
            if (s.data()[i] == match.data()[j]) {
                lcs[i][j] = lcs[i-1][j-1] + 1;
            } else {
                lcs[i][j] = std::max(lcs[i-1][j], lcs[i][j-1]);
            }
        }
    }
    float lcsScore = 1 - static_cast<float>(lcs[n][m]) / static_cast<float>(match.size());

    const int l = std::max(n, m);

    return 1.0f;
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
            prio += PriorityTable::get(field) / dist;
        }

        float nKeywords = static_cast<float>(a.keywords.size());

        for (auto& key : a.keywords) {
            float dist = 1.0f + matchFunc(key, s);
            prio += PriorityTable::get("keywords") / nKeywords / dist;
        }

        float nCategories = static_cast<float>(a.categories.size());

        for (auto& cat : a.categories) {
            float dist = 1.0f + matchFunc(cat, s);
            prio += PriorityTable::get("categories") / nCategories / dist;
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