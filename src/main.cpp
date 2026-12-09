#include "app/app.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <toml++/toml.hpp>

namespace {

toml::table loadConfig() {
    const auto path = std::filesystem::path(g_get_home_dir()) /
                      ".config/thistle-web-search/config.toml";
    std::ifstream file(path);
    if (!file) {
        if (std::filesystem::exists(path)) {
            std::cerr << "Could not open " << path << '\n';
        }
        return {};
    }

    try {
        return toml::parse(file, path.string());
    } catch (const toml::parse_error& error) {
        std::cerr << error << '\n';
        return {};
    }
}

}

int main(int argc, char** argv) {
    const auto config = loadConfig();
    bthistle::ThistleApp app(argc, argv, config);
    app.run();
}
