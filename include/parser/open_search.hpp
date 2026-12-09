#pragma once

#include <string>
#include <vector>

namespace firshell {

class OpenSearchParser {
public:
    static std::vector<std::string> parse(const std::string& response);
};

}
