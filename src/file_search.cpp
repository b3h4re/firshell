#include "file_search.hpp"
#include "field_priority.hpp"

#include <algorithm>
#include <cstddef>
#include <gio/gio.h>
#include <gio/gdesktopappinfo.h>
#include <glib.h>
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
    Comp toUse = nullptr;

    switch (alg) {
        case SearchAlgorithms::Exact: { toUse = AppSearcher::exact; break; }
        case SearchAlgorithms::SubString: { toUse = &AppSearcher::substring; break; }
        case SearchAlgorithms::ApproximateSubsequenceMatching: { toUse = &AppSearcher::subsequence; break; }
        case SearchAlgorithms::Levenshtein: { toUse = &AppSearcher::exact; break; }
    }

    std::string safeQuery = safeString(query);

    return match(safeQuery, toUse);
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


std::vector<std::pair<float, int>> AppSearcher::match(const std::string& s, Comp matchFunc) {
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