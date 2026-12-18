#pragma once

#include "provider.hpp"
#include "file_search.hpp"
#include <toml++/toml.hpp>
#include <vector>
#include <unordered_map>
#include <memory>
#include <future>
#include <glibmm/dispatcher.h>
#include <gtkmm.h>
#include <gtk-layer-shell.h>
#include <gtkmm/application.h>

namespace firshell {

class FirShellApp {
public:
    FirShellApp(int& argc, char**& argv, const toml::table& config = {});

    FirShellApp(const FirShellApp&) = delete;
    FirShellApp& operator=(const FirShellApp&) = delete;
    FirShellApp(FirShellApp&&) = delete;
    FirShellApp&& operator=(FirShellApp&&) = delete;


    void run();

private:
    Glib::RefPtr<Gtk::Application> gtkApp_;
    Gtk::Window window_;

    sigc::connection debounceTimer_;
    std::shared_ptr<SearchQuery> currentQuery_;
    std::shared_ptr<SearchProvider> searchProvider_ = std::make_shared<SearchProvider>();
    struct SuggestionRow {
        Gtk::Box* box;
        Gtk::Label* label;
    };
    std::vector<SuggestionRow> suggestionRows_;
    std::unordered_map<int, SuggestionRow> appRows_;
    std::vector<SuggestionRow> textRows_;
    std::unique_ptr<AppSearcher> appSearcher_;
    Glib::Dispatcher catalogReady_;
    std::future<std::unique_ptr<AppSearcher>> catalogWorker_;
    std::vector<int> appMatches_;
    SearchAlgorithms selectedAlg_;
    std::string typedInput_;
    int selectedRow_ = -1;
    bool launchPending_ = false;
    bool applyingSuggestion_ = false;
    bool showCommands_ = true;
    bool suggestCommands_ = true;
    bool suggestSearchOptions_ = true;
    bool showSearchEngine_ = true;
    bool showQuery_ = true;
    Gtk::Entry entry_;
    Gtk::ScrolledWindow suggestionScroll_;
    Gtk::Box suggestions_{Gtk::ORIENTATION_VERTICAL, 4};
    Gtk::FlowBox engines_;
    Gtk::Box root_;
    Gtk::Separator separator_;
    Gtk::Grid info_;
    Gtk::Label url_;
    Gtk::Label engineLabel_{"Search engine"};
    Gtk::Label engineValue_{"Google"};
    Gtk::Label queryLabel_{"Query"};
    Gtk::Label queryValue_{""};


    bool closeTerminalAfterExec_;
    bool keepTerminalForDisplay_;
    std::string terminal_;
    std::string terminalCommand_;
    std::string openIn_;
    std::vector<SearchEngine> providers_;


    void debounceSuggestions(SearchQuery query);
    void showSuggestions(const std::vector<std::string>& results);
    void updateQuery();
    void executeQuery();
    bool navigateSuggestions(GdkEventKey* event);


    void applyConfig(const toml::table& config);
    void setupWindow();
    void loadCss();

};


}
