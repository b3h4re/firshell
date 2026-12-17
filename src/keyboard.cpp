#include "keyboard.hpp"

namespace firshell {
namespace {
constexpr bool latin(char32_t c) noexcept {
    return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z');
}
constexpr bool cyrillic(char32_t c) noexcept {
    return (c >= U'а' && c <= U'я') || (c >= U'А' && c <= U'Я')
        || c == U'ё' || c == U'Ё';
}
} // namespace

double KeyboardLut::get(char32_t a, char32_t b) const noexcept {
    if (a == b) return 1.0; // also covers unknown identical code points
    if (a == U' ' || b == U' ') return 0.0;
    const int i = keyboard_layout::index(a), j = keyboard_layout::index(b);
    if (i < 0 || j < 0) return 0.0;
    const bool cross = (latin(a) && cyrillic(b)) || (cyrillic(a) && latin(b));
    const double factor = (i == j ? sameKeyFactor_ : 1.0)
                        * (cross ? crossScriptFactor_ : 1.0);
    return factor * values_[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
}

} // namespace firshell
