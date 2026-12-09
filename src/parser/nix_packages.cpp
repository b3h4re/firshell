#include "parser/nix_packages.hpp"
#include <nlohmann/json.hpp>

namespace firshell {

std::vector<std::string> NixPackagesParser::parse(const std::string& response) {
    const auto json = nlohmann::json::parse(response, nullptr, false);
    std::vector<std::string> suggestions;
    const auto results = json.find("hits");
    if (results == json.end()) {
        return suggestions;
    }
    const auto hits = results->find("hits");
    if (hits == results->end() || !hits->is_array()) {
        return suggestions;
    }
    for (const auto& hit : *hits) {
        const auto source = hit.find("_source");
        if (source == hit.end()) {
            continue;
        }
        const auto name = source->find("package_attr_name");
        if (name != source->end() && name->is_string()) {
            suggestions.push_back(name->get<std::string>());
        }
    }
    return suggestions;
}

}
