#include <gtkmm.h>
#include <gtk-layer-shell.h>

#include <iostream>

int main(int argc, char** argv) {
    auto app = Gtk::Application::create(
        argc, argv, "org.lev.thistle-web-search"
    );

    Gtk::Window window;

    if (!gtk_layer_is_supported()) {
        std::cerr << "Layer shell is not supported\n";
        return 1;
    }

    // Turn the GTK window into a Wayland overlay.
    gtk_layer_init_for_window(window.gobj());

    gtk_layer_set_namespace(
        window.gobj(), "thistle-web-search"
    );

    gtk_layer_set_layer(
        window.gobj(),
        GTK_LAYER_SHELL_LAYER_OVERLAY
    );

    gtk_layer_set_keyboard_mode(
        window.gobj(),
        GTK_LAYER_SHELL_KEYBOARD_MODE_EXCLUSIVE
    );

    window.set_default_size(600, 60);
    window.set_decorated(false);
    window.set_border_width(12);

    Gtk::Entry entry;

    entry.set_placeholder_text("Search or enter URL...");
    window.add(entry);

    // Enter
    entry.signal_activate().connect([&]() {
        std::cout << entry.get_text() << std::endl;
        window.hide();
    });

    // Escape
    window.signal_key_press_event().connect(
        [&](GdkEventKey* event) {
            if (event->keyval == GDK_KEY_Escape) {
                window.hide();
                return true;
            }

            return false;
        }, false
    );

    auto css = Gtk::CssProvider::create();
    css-> load_from_path("style.css");

    Gtk::StyleContext::add_provider_for_screen(
        Gdk::Screen::get_default(),
        css,
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION
    );

    window.show_all();
    entry.grab_focus();

    return app->run(window);
}
