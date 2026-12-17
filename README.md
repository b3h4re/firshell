# FirShell

> ** AI Disclosure ** - Ai has been used for writing code but is not responsible for design decisions.

https://github.com/user-attachments/assets/111e5b07-acd7-4282-9d10-ea68498c7ca4

A keyboard-driven application and web search launcher for Wayland. Run `fir`, type to find an installed application, and press **Enter** to launch the selected or highest-ranked match. Requires a compositor with layer-shell support.

| Input | Action |
| --- | --- |
| `fire` | Find matching installed applications |
| `:s:g linux audio` | Search Google |
| `:s:gh waybar` | Search GitHub |
| `:x ls -la` | Run a shell command in a terminal |
| `:u example.org` | Open a URL |
| `:s:` | Show search engine commands |
| `:` | Show matching commands |

Use **↑ / ↓** to select a suggestion and keep typing to edit it. **Esc** closes the launcher.

## Install

From the repository root:

- **Arch Linux** (requires `base-devel`): `(cd packaging/arch && makepkg -si)`
- **Nix with flakes**: `nix profile install .` or try it with `nix run .`
- **Nix without flakes**: `nix-build && ./result/bin/fir`

For a manual build, install a C++20 compiler, CMake, pkg-config, GTK 3, gtkmm 3, gtk-layer-shell, libcurl, nlohmann/json, toml++, SentencePiece, and Abseil. Then run:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/fir
```

## Configuration

Set search engines, suggestions, and the URL opener in `~/.config/firshell/config.toml`. Use bare command names in provider entries. For example, `"g"` registers `:s:g`. Customize the appearance in `~/.config/firshell/style.css`. Both files are optional. See the [example config](default.toml) and [stylesheet](style.css).

The top-level `terminal = "default"` setting uses `xdg-terminal-exec` when available, then tries `$TERMINAL`, `x-terminal-emulator`, and installed terminal emulators. Set `terminal = "kitty"` to choose Kitty explicitly. Pressing Enter on `:x <command>` runs the command with `/bin/sh -c`, including pipes and redirections.

By default, `:x` waits for Enter before closing the terminal. Set `keep_terminal_for_display = false` to close immediately after the command finishes. Set `close_terminal_after_exec = false` to continue at an interactive shell prompt regardless of the display setting. Both options are top-level booleans and default to `true`.

Set the top-level `search_algorithm = "tokenizer"` in your TOML configuration to use
SentencePiece token search with BM25 ranking. The bundled `fir-token-1` model is
loaded and the application index cached on the first tokenizer search.

Use `search_algorithm = "firchoice"` for a normalized weighted sum of LCS query coverage,
SentencePiece token query coverage, and Levenshtein similarity (weights 0.5, 1,
and 1/3). FirChoice gives generic names, descriptions, keywords, and categories
more influence so purpose queries such as `browser` surface web browsers.
Keywords and categories use their best match, so extra tags do not dilute relevance.

[GPL-3.0-or-later](LICENSE)
