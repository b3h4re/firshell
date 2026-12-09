#pragma once

#include <gtkmm.h>
#include <gtk-layer-shell.h>
#include <gtkmm/application.h>

namespace bgtk {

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
    Gtk::Entry entry_;


    void setupWindow();
    void loadCss();

};


}