#pragma once

#include <string>
#include <vector>

namespace bthistle {

class YouTubeParser {
public:
    static std::vector<std::string> parse(const std::string& response);
};

}
