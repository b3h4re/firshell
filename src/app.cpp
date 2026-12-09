#include "app/app.hpp"
#include <stdexcept>

#include <iostream>


namespace bgtk {

ThistleApp::ThistleApp(int& argc, char**& argv) 
            : gtkApp_(Gtk::Application::create(argc, argv, "org.b3h4re.thistle")) {

    setupWindow();
    loadCss();
}

void ThistleApp::setupWindow() {
    if (!gtk_layer_is_supported()) {
        throw std::runtime_error("Layer shell is not supported");
    }

    // Turn the GTK window into a Wayland overlay.
    gtk_layer_init_for_window(window_.gobj());

    gtk_layer_set_namespace(
        window_.gobj(), "thistle"
    );

    gtk_layer_set_layer(
        window_.gobj(),
        GTK_LAYER_SHELL_LAYER_OVERLAY
    );

    gtk_layer_set_keyboard_mode(
        window_.gobj(),
        GTK_LAYER_SHELL_KEYBOARD_MODE_EXCLUSIVE
    );

    window_.set_default_size(600, 60);
    window_.set_decorated(false);
    window_.set_border_width(12);

    entry_.set_placeholder_text("Search or enter URL...");
    window_.add(entry_);

    // Enter
    entry_.signal_activate().connect([&]() {
        std::cout << entry_.get_text() << std::endl;
        window_.hide();
    });

    // Escape
    window_.signal_key_press_event().connect(
        [&](GdkEventKey* event) {
            if (event->keyval == GDK_KEY_Escape) {
                window_.hide();
                return true;
            }

            return false;
        }, false
    );
}

void ThistleApp::loadCss() {
    auto css = Gtk::CssProvider::create();
    css-> load_from_path("style.css");

    Gtk::StyleContext::add_provider_for_screen(
        Gdk::Screen::get_default(),
        css,
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION
    );
}


void ThistleApp::run() {
    window_.show_all();
    entry_.grab_focus();

    gtkApp_->run(window_);
}


}