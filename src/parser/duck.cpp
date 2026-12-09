#include "parser/duck.hpp"
#include <nlohmann/json.hpp>

namespace firshell {

std::vector<std::string> DuckParser::parse(const std::string& response) {
    const auto json = nlohmann::json::parse(response, nullptr, false);
    std::vector<std::string> suggestions;
    if (json.is_array()) {
        for (const auto& item : json) {
            const auto phrase = item.find("phrase");
            if (phrase != item.end() && phrase->is_string()) {
                suggestions.push_back(phrase->get<std::string>());
            }
        }
    }
    return suggestions;
}

}
