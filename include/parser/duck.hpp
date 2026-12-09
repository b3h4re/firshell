#pragma once

#include <string>
#include <vector>

namespace firshell {

class DuckParser {
public:
    static std::vector<std::string> parse(const std::string& response);
};

}
