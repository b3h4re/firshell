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
#include <gio/gio.h>
#include <gio/gdesktopappinfo.h>
#include <glib.h>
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
    CompVariant matcher;

    switch (alg) {
        case SearchAlgorithms::Exact: { matcher = exact; break; }
        case SearchAlgorithms::SubString: { matcher = substring; break; }
        case SearchAlgorithms::ApproximateSubsequenceMatching: { matcher = subsequence; break; }
        case SearchAlgorithms::Levenshtein: { matcher = levenshtein; break; }
        case SearchAlgorithms::FuzzyvV1: { matcher = scoreFuzzyV1; break; }
        default:
            throw std::invalid_argument("Unknown search method");
    }
    return matchVar(query, matcher);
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

// Rank by cumulative score. Equal scores retain parent order, then position order.
double beamAlignment(const Text& longer, const Text& shorter) {
    using F = FzfConstants;
    static constexpr KeyboardLut lut(F::SIGMA_PX, F::SAME_KEY_FACTOR, F::CROSS_SCRIPT_FACTOR);
    static const double baseline = std::pow(0.5, F::Q);
    const auto n = longer.size();
    struct Choice {
        double score;
        std::size_t position;
        std::size_t parent;
    };
    std::array<Choice, F::K> beam, next;
    std::size_t count = 0;
    auto retain = [&](Choice choice) {
        if (count == F::K && choice.score <= next[count - 1].score) return;
        if (count < F::K) ++count;
        std::size_t slot = count - 1;
        while (slot && choice.score > next[slot - 1].score) {
            next[slot] = next[slot - 1];
            --slot;
        }
        next[slot] = choice;
    };

    std::vector<unsigned char> boundaries(n);
    std::vector<double> previous(n), current(n);
    for (std::size_t j = 0; j < n; ++j) {
        boundaries[j] = boundary(longer, j);
        previous[j] = lut.get(longer[j], shorter[0]);
        retain({F::ALPHA * previous[j] + F::GAMMA * previous[j] * boundaries[j], j, 0});
    }
    if (shorter.size() == 1) return next[0].score;

    const std::size_t words = (n - 1) / 64 + 1;
    std::vector<std::uint64_t> visited(F::K * words), scratch(visited.size());
    for (std::size_t l = 1; l < shorter.size(); ++l) {
        const auto parents = count;
        std::copy_n(next.begin(), parents, beam.begin());
        // Copy only surviving paths, once per level, into a separate generation.
        for (std::size_t p = 0; p < parents; ++p) {
            auto* bits = scratch.data() + p * words;
            std::copy_n(visited.data() + beam[p].parent * words, words, bits);
            const auto i = beam[p].position;
            bits[i / 64] |= std::uint64_t{1} << (i % 64);
        }
        visited.swap(scratch);
        count = 0;
        const bool atBoundary = boundary(shorter, l);
        const bool distinct = shorter[l - 1] != shorter[l];
        for (std::size_t j = 0; j < n; ++j) current[j] = lut.get(longer[j], shorter[l]);
        for (std::size_t p = 0; p < parents; ++p) {
            const auto i = beam[p].position;
            const auto* bits = visited.data() + p * words;
            const double u = previous[i];
            for (std::size_t j = 0; j < n; ++j) {
                if (bits[j / 64] & (std::uint64_t{1} << (j % 64))) continue;
                const double v = current[j];
                const auto gap = i > j ? i - j : j - i;
                const double affinity = std::clamp(
                    (std::pow(0.5 + 0.25 * (u + v), F::Q) - baseline) / (1.0 - baseline),
                    0.0, 1.0);
                double weight = F::ALPHA * v + F::ETA * affinity - F::LAMBDA * (gap - 1);
                if (atBoundary && boundaries[j]) weight += F::GAMMA * v;
                if (j > i && gap == 1) weight += F::BETA * u * v;
                if (j < i) {
                    weight -= F::RHO * gap;
                    if (gap == 1 && distinct && longer[i] != longer[j]) weight += F::TAU * u * v;
                }
                retain({beam[p].score + weight, j, p});
            }
        }
        previous.swap(current);
    }
    return next[0].score;
}

} // namespace

float AppSearcher::scoreFuzzyV1(const std::string& s, const std::string& query) {
    using F = FzfConstants;
    const auto d=decode(s), q=decode(query);
    if (d.empty() || q.empty()) return -1.0f;
    const auto& longer=d.size()>=q.size() ? d : q;
    const auto& shorter=d.size()>=q.size() ? q : d;
    const double alignment=beamAlignment(longer,shorter)/q.size();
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

        if (!a.keywords.empty()) {
            double keywordSum = 0.0;
            for (const auto& keyword : a.keywords) {
                keywordSum += score(safeString(keyword), s);
            }
            prio += PriorityTable::get("keywords") * (keywordSum / a.keywords.size());
        }
        for (const auto& category : a.categories) {
            prio += PriorityTable::get("categories") * score(safeString(category), s);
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
