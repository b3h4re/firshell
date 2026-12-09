#pragma once

#include <string>
#include <vector>

namespace firshell {

class GitHubParser {
public:
    static std::vector<std::string> parse(const std::string& response);
};

}
