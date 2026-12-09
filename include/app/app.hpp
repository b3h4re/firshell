#pragma once

#include "provider.hpp"
#include <gtkmm.h>
#include <gtk-layer-shell.h>
#include <gtkmm/application.h>

namespace bthistle {

class ThistleApp {
public:
    ThistleApp(int& argc, char**& argv);

    ThistleApp(const ThistleApp&) = delete;
    ThistleApp& operator=(const ThistleApp&) = delete;
    ThistleApp(ThistleApp&&) = delete;
    ThistleApp&& operator=(ThistleApp&&) = delete;


    void run();

private:
    Glib::RefPtr<Gtk::Application> gtkApp_;
    Gtk::Window window_;

    sigc::connection debounce_timer;
    Gtk::Entry entry_;
    Gtk::FlowBox engines_;
    Gtk::Box root_;
    Gtk::Separator separator_;
    Gtk::Grid info_;
    Gtk::Label url_;
    Gtk::Label engineLabel_{"Search engine"};
    Gtk::Label engineValue_{"Google"};
    Gtk::Label queryLabel_{"Query"};
    Gtk::Label queryValue_{""};

    bthistle::SearchProvider provider_{};


    std::vector<SearchEngine> providers_;


    void onChangedDebouncer();
    bool processQuesry();


    void setupWindow();
    void loadCss();

};


}