#include "parser/youtube.hpp"
#include <nlohmann/json.hpp>

namespace bthistle {

std::vector<std::string> YouTubeParser::parse(const std::string& response) {
    const auto json = nlohmann::json::parse(response, nullptr, false);
    std::vector<std::string> suggestions;
    if (!json.is_array() || json.size() < 2 || !json[1].is_array()) {
        return suggestions;
    }
    for (const auto& entry : json[1]) {
        const auto& title = entry.is_array() && !entry.empty() ? entry[0] : entry;
        if (title.is_string()) {
            suggestions.push_back(title.get<std::string>());
        }
    }
    return suggestions;
}

}
