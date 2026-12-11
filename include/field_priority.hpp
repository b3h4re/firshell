#pragma once

#define STR(x) #x

#include <unordered_map>
#include <string>
#include <vector>


namespace firshell {

class PriorityTable {
public:

    inline static float get(const std::string& field) {
        auto it = mapping.find(field);
        if (it == mapping.end()) {
            return 0.0f;
        }

        return (*it).second;
    }

    inline static std::vector<std::string> getFields() {
        std::vector<std::string> res{};

        for (auto p : mapping) {
            res.push_back(p.first);
        }

        return res;
    }

private:

    inline const static std::unordered_map<std::string, float> mapping = {
        {"id", 0.20f},
        {"desktopFilePath", 0.05},
        {"name", 10.0f},
        {"genericName", 0.65f},
        {"description", 0.5f},
        {"icon", 0.01f},
        {"executable", 0.8f},
        {"commandLine", 0.4f},
        {"keywords", 0.5f},
        {"categories", 0.4f}
    };

};


}