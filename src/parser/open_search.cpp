#include "parser/open_search.hpp"
#include <nlohmann/json.hpp>

namespace bthistle {

std::vector<std::string> OpenSearchParser::parse(const std::string& response) {
    const auto json = nlohmann::json::parse(response, nullptr, false);
    std::vector<std::string> suggestions;
    if (!json.is_array() || json.size() < 2 || !json[1].is_array()) {
        return suggestions;
    }
    for (const auto& entry : json[1]) {
        if (entry.is_string()) {
            suggestions.push_back(entry.get<std::string>());
        }
    }
    return suggestions;
}

}
