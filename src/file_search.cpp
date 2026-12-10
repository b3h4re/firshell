#include "file_search.hpp"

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
        app.id = safeString(g_app_info_get_id(info));
        app.name = safeString(g_app_info_get_name(info));
        app.executable = safeString(g_app_info_get_executable(info));
        app.commandLine = safeString(g_app_info_get_commandline(info));

        

        GIcon* icon = g_app_info_get_icon(info);

        if (icon) {
            char* str = g_icon_to_string(icon);
            app.icon = safeString(str);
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
                    app.keywords.emplace_back(keywords[i]);
                }
            }

            auto categories = g_desktop_app_info_get_categories(desktop);
            if (categories) {
                gchar** tokens = g_strsplit(categories, ";", -1);


                for (int i = 0; tokens[i]; ++i) {
                    app.categories.emplace_back(tokens[i]);
                }

                g_strfreev(tokens);
            }
        }

        apps_.push_back(std::move(app));
    }

    g_list_free_full(appsList, g_object_unref);
}


std::vector<ApplicationMetadata> AppSearcher::searchApp(const std::string& query, SearchAlgorithms alg) {
    if (query.empty()) {
        return apps_;
    }

    switch (alg) {
        case SearchAlgorithms::Exact: return exactMatch(query);
        case SearchAlgorithms::SubString: return subStringMatch(query);
        case SearchAlgorithms::ApproximateSubsequenceMatching: return subSequenceMatch(query);
        case SearchAlgorithms::Levenshtein: return levenshteinMatch(query);
    }

    return {};
}


bool AppSearcher::exact(const std::string& s1, const std::string& s2) {
    if (s1.empty() || s2.empty()) {
        return true;
    }

    const size_t n = std::min(s1.size(), s2.size());

    for (size_t i = 0; i < n; ++i) {
        if (s1.data()[i] != s2.data()[2]) {
            return false;
        }
    }

    return true;
}

std::vector<ApplicationMetadata> AppSearcher::exactMatch(const std::string& s) {
    std::vector<ApplicationMetadata> res{};

    for (auto a : apps_) {
        if (exact(s, a.name)) {
            res.push_back(a);
            continue;
        }

        if (exact(s, a.id)) {
            res.push_back(a);
            continue;
        }

    }

    return res;
}



std::vector<ApplicationMetadata> AppSearcher::subStringMatch(const std::string& s) {
    return {};
}
std::vector<ApplicationMetadata> AppSearcher::subSequenceMatch(const std::string& s) {
    return {};
}
std::vector<ApplicationMetadata> AppSearcher::levenshteinMatch(const std::string& s) {
    return {};
}



}