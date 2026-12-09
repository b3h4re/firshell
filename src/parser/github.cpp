#include "parser/github.hpp"
#include <nlohmann/json.hpp>

namespace bthistle {

std::vector<std::string> GitHubParser::parse(const std::string& response) {
    const auto json = nlohmann::json::parse(response, nullptr, false);
    std::vector<std::string> suggestions;
    const auto items = json.find("items");
    if (items == json.end() || !items->is_array()) {
        return suggestions;
    }
    for (const auto& item : *items) {
        const auto name = item.find("full_name");
        if (name != item.end() && name->is_string()) {
            suggestions.push_back(name->get<std::string>());
        }
    }
    return suggestions;
}

}
