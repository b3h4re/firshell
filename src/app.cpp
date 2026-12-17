#include "app/app.hpp"
#include "file_search.hpp"
#include <gtkmm/box.h>
#include <stdexcept>

#include <gio/gio.h>
#include <gio/gdesktopappinfo.h>
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>


namespace firshell {

FirShellApp::FirShellApp(int& argc, char**& argv, const toml::table& config)
            : gtkApp_(Gtk::Application::create(argc, argv, "org.b3h4re.firshell")) {

    g_set_application_name("FirShell");
    window_.set_title("FirShell");
    applyConfig(config);
    setupWindow();
    loadCss();
}

void FirShellApp::applyConfig(const toml::table& cfg) {
    closeTerminalAfterExec_ = cfg["close_terminal_after_exec"].value_or(true);
    keepTerminalForDisplay_ = cfg["keep_terminal_for_display"].value_or(true);
    terminal_ = cfg["terminal"].value_or(std::string("default"));
    openIn_ = cfg["search"]["open_in"].value_or(std::string("default"));
    showCommands_ = cfg["show_commands"].value_or(true);
    const auto suggestions = cfg["suggestions"];
    const bool enabled = suggestions["enable"].value_or(
        suggestions["enabled"].value_or(cfg["show_search_suggestions"].value_or(true)));
    suggestCommands_ = enabled && suggestions["suggest_commands"].value_or(true);
    suggestSearchOptions_ = enabled && suggestions["suggest_search_options"].value_or(true);
    showSearchEngine_ = cfg["show_search_engine"].value_or(true);
    showQuery_ = cfg["show_query"].value_or(true);

    std::string algStr = cfg["search_algorithm"].value_or(std::string("exact"));

    if (algStr == "exact") {
        selectedAlg_ = SearchAlgorithms::Exact;
    } else if (algStr == "substring") {
        selectedAlg_ = SearchAlgorithms::SubString;
    } else if (algStr == "subsequence") {
        selectedAlg_ = SearchAlgorithms::ApproximateSubsequenceMatching;
    } else if (algStr == "firchoice") {
        selectedAlg_ = SearchAlgorithms::FirChoice;
    } else if (algStr == "tokenizer") {
        selectedAlg_ = SearchAlgorithms::Tokenizer;
    } else if (algStr == "levenshtein") {
        selectedAlg_ = SearchAlgorithms::Levenshtein;
    } else if (algStr == "fuzzyv1") {
        selectedAlg_ = SearchAlgorithms::FuzzyvV1;
    } else {
        selectedAlg_ = SearchAlgorithms::Exact;
    }

    providers_ = {
        {SearchType::OpenSearch, ":s:g", "Google", "https://google.com/search?q=", "https://suggestqueries.google.com/complete/search?client=firefox&q="},
        {SearchType::DuckDuckGo, ":s:d", "DuckDuckGo", "https://duckduckgo.com/?q=", "https://duckduckgo.com/ac/?q="},
        {SearchType::OpenSearch, ":s:b", "Bing", "https://bing.com/search?q=", "https://api.bing.com/osjson.aspx?query="},
        {SearchType::YouTube, ":s:yt", "YouTube","https://youtube.com/results?search_query=", "https://suggestqueries.google.com/complete/search?client=firefox&ds=yt&q="},
        {SearchType::OpenSearch, ":s:w", "Wikipedia", "https://en.wikipedia.org/w/index.php?search=", "https://en.wikipedia.org/w/api.php?action=opensearch&format=json&search="},
        {SearchType::OpenSearch, ":s:aw", "ArchWiki", "https://wiki.archlinux.org/index.php?search=", "https://wiki.archlinux.org/api.php?action=opensearch&format=json&search="},
        {SearchType::GitHub, ":s:gh", "GitHub", "https://github.com/search?q=", "https://api.github.com/search/repositories?q="}
    };

    const auto* entries = cfg["search"]["providers"].as_array();
    if (!entries) {
        return;
    }

    std::vector<SearchEngine> configured;
    for (const auto& entry : *entries) {
        const auto* row = entry.as_array();
        if (!row || (row->size() != 3 && row->size() != 4)) {
            continue;
        }

        auto command = (*row)[0].value<std::string>();
        auto name = (*row)[1].value<std::string>();
        auto url = (*row)[2].value<std::string>();
        if (!command || command->empty() || !name || name->empty() || !url || url->empty()) {
            continue;
        }

        std::string prefix = ":s:" + *command;
        if (command->find_first_of(" \t") != std::string::npos) {
            continue;
        }

        // A custom keyword can still use autocomplete for a known search URL.
        auto builtin = std::find_if(providers_.begin(), providers_.end(),
            [&](const SearchEngine& engine) { return engine.url == *url; });
        SearchType type = SearchType::OpenSearch;
        std::string suggestionsUrl = *url;
        if (builtin != providers_.end()) {
            type = builtin->type;
            suggestionsUrl = builtin->suggestionsUrl;
        }
        if (row->size() == 4) {
            auto endpoint = (*row)[3].value<std::string>();
            if (!endpoint || endpoint->empty()) {
                continue;
            }
            suggestionsUrl = std::move(*endpoint);
            type = SearchType::OpenSearch;
        }
        configured.push_back({type, std::move(prefix), std::move(*name), std::move(*url),
                              std::move(suggestionsUrl)});
    }

    if (!configured.empty()) {
        providers_ = std::move(configured);
    }
}

void FirShellApp::setupWindow() {
    if (!gtk_layer_is_supported()) {
        throw std::runtime_error("Layer shell is not supported");
    }

    // Turn the GTK window into a Wayland overlay.
    gtk_layer_init_for_window(window_.gobj());

    gtk_layer_set_namespace(
        window_.gobj(), "firshell"
    );

    gtk_layer_set_layer(
        window_.gobj(),
        GTK_LAYER_SHELL_LAYER_OVERLAY
    );

    gtk_layer_set_keyboard_mode(
        window_.gobj(),
        GTK_LAYER_SHELL_KEYBOARD_MODE_EXCLUSIVE
    );

    window_.set_default_size(620, 280);
    window_.set_size_request(620, 200);
    window_.set_decorated(false);
    window_.set_border_width(16);

    // Main vertical container
    root_ = Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12);
    window_.add(root_);

    // Search engine buttons
    engines_.set_selection_mode(Gtk::SELECTION_NONE);
    engines_.set_column_spacing(6);
    engines_.set_row_spacing(6);
    engines_.set_max_children_per_line(8);
    engines_.set_homogeneous(false);

    if (showCommands_) {
        root_.pack_start(engines_, Gtk::PACK_SHRINK);
    }

    // Search input
    entry_.set_placeholder_text("Search applications or enter a command...");

    entry_.signal_changed().connect(sigc::mem_fun(*this, &FirShellApp::updateQuery));
    entry_.signal_activate().connect(sigc::mem_fun(*this, &FirShellApp::executeQuery));
    entry_.signal_key_press_event().connect(sigc::mem_fun(*this, &FirShellApp::navigateSuggestions), false);
    root_.pack_start(entry_, Gtk::PACK_SHRINK);

    if (suggestCommands_ || suggestSearchOptions_) {
        suggestionScroll_.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
        suggestionScroll_.set_min_content_height(145);
        suggestionScroll_.add(suggestions_);
        root_.pack_end(suggestionScroll_, Gtk::PACK_SHRINK);
    }

    // Separator
    separator_ = Gtk::Separator(Gtk::ORIENTATION_HORIZONTAL);
    root_.pack_start(separator_, Gtk::PACK_SHRINK);

    // Information grid
    info_.set_row_spacing(8);
    info_.set_column_spacing(16);

    

    engineLabel_.set_xalign(0);
    queryLabel_.set_xalign(0);

    engineValue_.set_xalign(1);
    queryValue_.set_xalign(1);

    engineValue_.set_hexpand(true);
    queryValue_.set_hexpand(true);

    if (showSearchEngine_) {
        info_.attach(engineLabel_, 0, 0, 1, 1);
        info_.attach(engineValue_, 1, 0, 1, 1);
    }
    if (showQuery_) {
        info_.attach(queryLabel_, 0, 1, 1, 1);
        info_.attach(queryValue_, 1, 1, 1, 1);
    }

    if (showSearchEngine_ || showQuery_) {
        root_.pack_start(info_, Gtk::PACK_SHRINK);
    }

    // Generated URL
    url_.set_xalign(0);
    url_.set_line_wrap(true);
    url_.set_selectable(true);
    url_.get_style_context()->add_class("url-preview");

    root_.pack_start(url_, Gtk::PACK_SHRINK);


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

void FirShellApp::loadCss() {
    auto css = Gtk::CssProvider::create();
    const auto path = Glib::build_filename(g_get_home_dir(), ".config/firshell/style.css");
    try {
        css->load_from_path(path);
    } catch (const Glib::Error& error) {
        g_warning("Could not load %s: %s", path.c_str(), error.what().c_str());
        return;
    }

    Gtk::StyleContext::add_provider_for_screen(
        Gdk::Screen::get_default(),
        css,
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION
    );
}


void FirShellApp::run() {

    for (const auto& provider : providers_) {
        auto* button = Gtk::manage(
            new Gtk::Button(
                provider.prefix + " · " + provider.name
            )
        );

        engines_.insert(*button, -1);

        button->signal_clicked().connect(
            [&, prefix = provider.prefix]() {
                entry_.set_text(prefix + " ");
                entry_.grab_focus();
                entry_.set_position(-1);
            }
        );
    }


    window_.show_all();
    updateQuery();
    entry_.grab_focus();

    catalogReady_.connect([this] {
        try {
            appSearcher_ = catalogWorker_.get();
        } catch (const std::exception& error) {
            g_warning("Could not load application catalog: %s", error.what());
            return;
        }
        if (!entry_.get_text().raw().starts_with(':')) {
            updateQuery();
        }
    });
    catalogWorker_ = std::async(std::launch::async, [this] {
        try {
            auto catalog = std::make_unique<AppSearcher>();
            catalogReady_.emit();
            return catalog;
        } catch (...) {
            catalogReady_.emit();
            throw;
        }
    });
    gtkApp_->run(window_);
    debounceTimer_.disconnect();
    currentQuery_.reset();
}

static bool launchDirect(GDesktopAppInfo* desktop, GError** error) {
    const auto flags = static_cast<GSpawnFlags>(
        G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL);
    return g_desktop_app_info_launch_uris_as_manager(
        desktop, nullptr, nullptr, flags, nullptr, nullptr, nullptr, nullptr, error);
}

static bool launchExecFallback(GDesktopAppInfo* desktop, GError** error) {
    g_autoptr(GKeyFile) entry = g_key_file_new();
    if (!g_key_file_load_from_file(entry, g_desktop_app_info_get_filename(desktop),
                                   G_KEY_FILE_NONE, error)) {
        return false;
    }
    g_key_file_set_boolean(entry, G_KEY_FILE_DESKTOP_GROUP, "DBusActivatable", false);
    g_autoptr(GDesktopAppInfo) direct = g_desktop_app_info_new_from_keyfile(entry);
    if (!direct) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "Desktop entry has no usable Exec command");
        return false;
    }
    return launchDirect(direct, error);
}

static bool launchTerminal(std::string terminal, const std::string& command, GError** error) {
    if (terminal == "default") {
        const char* preferred = g_getenv("TERMINAL");
        const char* candidates[] = {"xdg-terminal-exec", preferred, "x-terminal-emulator",
                                    "gnome-terminal", "konsole", "kitty", "foot", "alacritty", "xterm"};
        terminal.clear();
        for (const char* candidate : candidates) {
            if (!candidate || !*candidate) continue;
            g_autofree char* path = g_find_program_in_path(candidate);
            if (path) {
                terminal = path;
                break;
            }
        }
        if (terminal.empty()) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "No terminal emulator found");
            return false;
        }
    }

    g_autofree char* name = g_path_get_basename(terminal.c_str());
    const std::string_view emulator(name);
    std::vector<const char*> args{terminal.c_str()};
    if (emulator == "gnome-terminal" || emulator == "kgx") {
        args.push_back("--");
    } else if (emulator == "wezterm") {
        args.insert(args.end(), {"start", "--"});
    } else if (emulator != "xdg-terminal-exec" && emulator != "kitty" && emulator != "foot") {
        args.push_back("-e");
    }
    args.insert(args.end(), {"/bin/sh", "-c", command.c_str(), nullptr});
    g_autoptr(GSubprocess) child = g_subprocess_newv(args.data(), G_SUBPROCESS_FLAGS_NONE, error);
    return child != nullptr;
}

void FirShellApp::executeQuery() {
    debounceTimer_.disconnect();
    if (launchPending_) return;
    if (!appMatches_.empty()) {
        const auto index = appMatches_[selectedRow_ >= 0 ? selectedRow_ : 0];
        const auto& app = appSearcher_->apps()[index];
        auto* desktop = g_desktop_app_info_new(app.id.c_str());
        if (!desktop) {
            g_warning("Could not find desktop entry %s", app.id.c_str());
            return;
        }
        if (g_desktop_app_info_get_boolean(desktop, "DBusActivatable")) {
            launchPending_ = true;
            g_app_info_launch_uris_async(G_APP_INFO(desktop), nullptr, nullptr, nullptr,
                [](GObject* source, GAsyncResult* result, gpointer data) {
                    auto* self = static_cast<FirShellApp*>(data);
                    self->launchPending_ = false;
                    g_autoptr(GError) error = nullptr;
                    if (!g_app_info_launch_uris_finish(G_APP_INFO(source), result, &error)) {
                        g_warning("Could not activate %s: %s", g_app_info_get_id(G_APP_INFO(source)),
                                  error->message);
                        if (!g_desktop_app_info_has_key(G_DESKTOP_APP_INFO(source), "Exec")) return;
                        g_clear_error(&error);
                        if (!launchExecFallback(G_DESKTOP_APP_INFO(source), &error)) {
                            g_warning("Could not launch %s: %s", g_app_info_get_id(G_APP_INFO(source)),
                                      error->message);
                            return;
                        }
                    }
                    self->window_.close();
                    self->gtkApp_->quit();
                }, this);
            g_object_unref(desktop);
            return;
        }
        GError* error = nullptr;
        const bool launched = launchDirect(desktop, &error);
        g_object_unref(desktop);
        if (!launched) {
            g_warning("Could not launch %s: %s", app.name.c_str(), error->message);
            g_error_free(error);
            return;
        }
        window_.close();
        gtkApp_->quit();
        return;
    }
    if (!terminalCommand_.empty()) {
        g_autoptr(GError) error = nullptr;
        std::string command = terminalCommand_;
        if (!closeTerminalAfterExec_) {
            command += "\nexec \"${SHELL:-/bin/sh}\" -i";
        } else if (keepTerminalForDisplay_) {
            command += "\nprintf '\\nPress Enter to close...'; IFS= read -r reply";
        }
        if (!launchTerminal(terminal_, command, &error)) {
            g_warning("Could not launch terminal: %s", error->message);
            return;
        }
        window_.close();
        gtkApp_->quit();
        return;
    }
    const auto url = url_.get_text();
    if (url.empty() || queryValue_.get_text().empty()) {
        return;
    }

    GError* error = nullptr;
    if (openIn_.empty() || openIn_ == "default") {
        g_app_info_launch_default_for_uri(url.c_str(), nullptr, &error);
    } else {
        const auto flags = static_cast<GSubprocessFlags>(
            G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
        auto* process = g_subprocess_new(flags, &error,
                                         openIn_.c_str(), url.c_str(), nullptr);
        if (process) {
            g_object_unref(process);
        }
    }
    if (error) {
        g_warning("Could not open URL: %s", error->message);
        g_error_free(error);
        return;
    }
    window_.hide();
    gtkApp_->quit();
}

void FirShellApp::updateQuery() {
    const std::string input = entry_.get_text().raw();
    if (!applyingSuggestion_) {
        debounceTimer_.disconnect();
        currentQuery_.reset();
        showSuggestions({});
        typedInput_ = input;
    }
    std::string query = input;
    const SearchEngine* selected = nullptr;
    appMatches_.clear();
    terminalCommand_.clear();
    url_.set_text("");
    url_.set_visible(false);

    if (input.starts_with(':')) {
        const auto end = input.find_first_of(" \t");
        const auto keyword = input.substr(0, end);
        const auto start = input.find_first_not_of(" \t", end);
        if (suggestCommands_ && !applyingSuggestion_ && end == std::string::npos) {
            std::vector<std::string> commands;
            for (const auto& provider : providers_) {
                if (provider.prefix.starts_with(keyword)) {
                    commands.push_back(provider.prefix + "   - search via " + provider.name);
                }
            }
            if (std::string_view(":u").starts_with(keyword)) {
                commands.push_back(":u   - launch url in " +
                    (openIn_.empty() || openIn_ == "default" ? std::string("default browser") : openIn_));
            }
            if (std::string_view(":x").starts_with(keyword)) {
                commands.push_back(":x   - run a terminal command");
            }
            showSuggestions(commands);
        }
        if (keyword == ":x") {
            terminalCommand_ = start == std::string::npos ? "" : input.substr(start);
            engineValue_.set_text("Terminal");
            queryValue_.set_text(terminalCommand_);
            return;
        }
        if (keyword == ":u") {
            query = start == std::string::npos ? "" : input.substr(start);
            url_.show();
            engineValue_.set_text("URL");
            queryValue_.set_text(query);
            url_.set_text(!query.empty() && !g_uri_peek_scheme(query.c_str())
                              ? "https://" + query : query);
            return;
        }

        for (const auto& provider : providers_) {
            if (provider.prefix == keyword) {
                selected = &provider;
                query = start == std::string::npos ? "" : input.substr(start);
                break;
            }
        }
    }

    if (!selected) {
        const bool command = input.starts_with(':');
        engineValue_.set_text(command ? "Command" : "Applications");
        queryValue_.set_text(input);
        if (command || !appSearcher_) {
            return;
        }
        const auto& apps = appSearcher_->apps();
        if (input.empty()) {
            if (!suggestSearchOptions_) {
                return;
            }
            for (std::size_t i = 0; i < apps.size(); ++i) {
                appMatches_.push_back(static_cast<int>(i));
            }
            std::stable_sort(appMatches_.begin(), appMatches_.end(), [&](int a, int b) {
                return apps[a].name < apps[b].name;
            });
        } else {
            for (const auto& [priority, index] : appSearcher_->searchApp(input, selectedAlg_)) {
                if (priority <= 0) {
                    break;
                }
                appMatches_.push_back(index);
            }
        }
        if (suggestSearchOptions_) {
            std::vector<std::string> names;
            names.reserve(appMatches_.size());
            for (int index : appMatches_) {
                names.push_back(apps[index].name);
            }
            showSuggestions(names);
        }
        return;
    }

    url_.show();
    if (suggestSearchOptions_ && !applyingSuggestion_ && suggestionRows_.empty() && !query.empty()) {
        debounceSuggestions({selected->type, query, selected->suggestionsUrl});
    }
    // Encode the query for use inside a URL
    gchar* encoded = g_uri_escape_string(
        query.c_str(), nullptr, FALSE
    );

    engineValue_.set_text(selected->name);
    queryValue_.set_text(query);
    url_.set_text(selected->url + encoded);

    g_free(encoded);
}


bool FirShellApp::navigateSuggestions(GdkEventKey* event) {
    if (suggestionRows_.empty() ||
        (event->state & gtk_accelerator_get_default_mod_mask())) {
        return false;
    }

    if (event->keyval == GDK_KEY_Return || event->keyval == GDK_KEY_KP_Enter) {
        if (selectedRow_ >= 0 && appMatches_.empty()) {
            showSuggestions({});
        }
        return false;
    }

    const bool down = event->keyval == GDK_KEY_Down || event->keyval == GDK_KEY_KP_Down;
    const bool up = event->keyval == GDK_KEY_Up || event->keyval == GDK_KEY_KP_Up;
    if (!down && !up) {
        return false;
    }

    if (selectedRow_ >= 0) {
        suggestionRows_[selectedRow_].box->get_style_context()->remove_class("selected-suggestion");
    }
    selectedRow_ += down ? 1 : -1;
    if (selectedRow_ >= static_cast<int>(suggestionRows_.size())) {
        selectedRow_ = -1;
    } else if (selectedRow_ < -1) {
        selectedRow_ = static_cast<int>(suggestionRows_.size()) - 1;
    }

    std::string input = typedInput_;
    if (selectedRow_ >= 0) {
        const auto& row = suggestionRows_[selectedRow_];
        const auto bounds = row.box->get_allocation();
        suggestionScroll_.get_vadjustment()->clamp_page(bounds.get_y(), bounds.get_y() + bounds.get_height());
        row.box->get_style_context()->add_class("selected-suggestion");
        if (!appMatches_.empty()) {
            return true;
        }
        if (currentQuery_) {
            // Search completions replace only the query after the command.
            input.replace(input.size() - currentQuery_->text.size(), std::string::npos, row.label->get_text().raw());
        } else {
            const auto label = row.label->get_text().raw();
            input = label.substr(0, label.find(' ')) + " ";
        }
    }

    if (selectedRow_ < 0 && !appMatches_.empty()) {
        suggestionScroll_.get_vadjustment()->set_value(0);
        return true;
    }
    applyingSuggestion_ = true;
    entry_.set_text(input);
    entry_.set_position(-1);
    applyingSuggestion_ = false;
    return true;
}

void FirShellApp::debounceSuggestions(SearchQuery query) {
    currentQuery_ = std::make_shared<SearchQuery>(std::move(query));
    debounceTimer_ = Glib::signal_timeout().connect([this]() {
        struct Request {
            FirShellApp* app;
            std::weak_ptr<SearchQuery> current;
            SearchQuery query;
            std::vector<std::string> results;
            std::shared_ptr<SearchProvider> provider;
        };

        // GTask runs the fetch on a worker and dispatches completion on the GTK thread.
        auto* task = g_task_new(nullptr, nullptr, [](GObject*, GAsyncResult* result, gpointer) {
            auto* request = static_cast<Request*>(g_task_get_task_data(G_TASK(result)));
            if (!request->current.expired()) {
                request->app->showSuggestions(request->results);
            }
        }, nullptr);
        g_task_set_task_data(task, new Request{this, currentQuery_, *currentQuery_, {}, searchProvider_},
            [](gpointer data) { delete static_cast<Request*>(data); });
        g_task_run_in_thread(task, [](GTask* task, gpointer, gpointer data, GCancellable*) {
            auto* request = static_cast<Request*>(data);
            try {
                request->results = request->provider->fetch(request->query,
                    [current = request->current]() { return current.expired(); });
            } catch (const std::exception& error) {
                g_warning("Suggestion request failed: %s", error.what());
            }
            g_task_return_boolean(task, TRUE);
        });
        g_object_unref(task);
        return false;
    }, 300);
}

void FirShellApp::showSuggestions(const std::vector<std::string>& results) {
    selectedRow_ = -1;
    for (const auto& row : suggestionRows_) {
        row.box->get_style_context()->remove_class("selected-suggestion");
        row.box->hide();
    }
    suggestionRows_.clear();
    for (std::size_t i = 0; i < results.size(); ++i) {
        const bool application = !appMatches_.empty();
        const auto cached = application ? appRows_.find(appMatches_[i]) : appRows_.end();
        if (cached != appRows_.end() || (!application && i < textRows_.size())) {
            const auto row = application ? cached->second : textRows_[i];
            if (!application) row.label->set_text(results[i]);
            suggestions_.reorder_child(*row.box, static_cast<int>(i));
            row.box->show();
            suggestionRows_.push_back(row);
            continue;
        }
        auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
        // Cached rows stay parented; show_all() must not reveal inactive matches.
        row->set_no_show_all(true);
        row->get_style_context()->add_class("suggestion-row");
        auto* label = Gtk::manage(new Gtk::Label(results[i]));
        label->set_xalign(0);
        label->set_single_line_mode(true);
        label->set_ellipsize(Pango::ELLIPSIZE_END);
        if (!appMatches_.empty()) {
            const auto& iconName = appSearcher_->apps()[appMatches_[i]].icon;
            GIcon* icon = iconName.empty() ? nullptr : g_icon_new_for_string(iconName.c_str(), nullptr);
            if (!icon) {
                icon = g_themed_icon_new("application-x-executable");
            }
            auto* image = Gtk::manage(new Gtk::Image());
            gtk_image_set_from_gicon(image->gobj(), icon, GTK_ICON_SIZE_MENU);
            g_object_unref(icon);
            row->pack_start(*image, Gtk::PACK_SHRINK);
            auto sizeIconToText = [label, image]() {
                int height = 0;
                pango_layout_get_pixel_size(gtk_label_get_layout(label->gobj()), nullptr, &height);
                image->set_pixel_size(std::max(1, height));
            };
            label->signal_style_updated().connect(sigc::track_obj(sizeIconToText, *image));
            sizeIconToText();
        }
        row->pack_start(*label, Gtk::PACK_EXPAND_WIDGET);
        suggestions_.pack_start(*row, Gtk::PACK_SHRINK);
        suggestions_.reorder_child(*row, static_cast<int>(i));
        suggestionRows_.push_back({row, label});
        if (application) {
            appRows_.emplace(appMatches_[i], SuggestionRow{row, label});
        } else {
            textRows_.push_back({row, label});
        }
        row->show_all_children();
        row->show();
    }
    suggestionScroll_.get_vadjustment()->set_value(0);
}

}
