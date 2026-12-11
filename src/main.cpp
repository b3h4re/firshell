#include "app/app.hpp"
#include "file_search.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <toml++/toml.hpp>

namespace {

toml::table loadConfig() {
    const auto path = std::filesystem::path(g_get_home_dir()) /
                      ".config/firshell/config.toml";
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
    firshell::FirShellApp app(argc, argv, config);
    app.run();

    // firshell::AppSearcher searcher{};

    // const auto& apps = searcher.apps();

    // auto res = searcher.searchApp("browser", firshell::SearchAlgorithms::Levenshtein);

    // int count = 0;
    // for (auto [prio, id] : res) {
    //     count++;
    //     std::cout << count << ") " << apps.at(id).name << " - " << prio << "\n";
    // }


}
