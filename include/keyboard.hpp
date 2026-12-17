#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace firshell {
namespace keyboard_layout {

struct Point { int x, y; };
struct Key { std::u32string_view characters; Point position; };

// Original v4 notebook pixel coordinates. Characters on the same physical
// key share one entry (including shifted and Russian layout characters).
inline constexpr std::array<Key, 48> keys{{
    {U"`~Ёё", {126, 197}},
    {U"!1", {236, 195}},
    {U"2@", {355, 194}},
    {U"#3", {475, 193}},
    {U"$4", {599, 191}},
    {U"%5", {720, 189}},
    {U"6^", {843, 188}},
    {U"&7", {965, 186}},
    {U"*8", {1088, 185}},
    {U"(9", {1213, 183}},
    {U")0", {1337, 182}},
    {U"-_", {1462, 180}},
    {U"+=", {1586, 179}},
    {U"QqЙй", {287, 311}},
    {U"WwЦц", {409, 310}},
    {U"EeУу", {530, 308}},
    {U"RrКк", {651, 307}},
    {U"TtЕе", {775, 306}},
    {U"YyНн", {898, 304}},
    {U"UuГг", {1022, 303}},
    {U"IiШш", {1146, 302}},
    {U"OoЩщ", {1270, 300}},
    {U"PpЗз", {1396, 299}},
    {U"[{Хх", {1521, 298}},
    {U"]}Ъъ", {1647, 296}},
    {U"\\|", {1789, 294}},
    {U"AaФф", {315, 434}},
    {U"SsЫы", {437, 433}},
    {U"DdВв", {559, 432}},
    {U"FfАа", {680, 430}},
    {U"GgПп", {804, 429}},
    {U"HhРр", {928, 427}},
    {U"JjОо", {1053, 426}},
    {U"KkЛл", {1178, 425}},
    {U"LlДд", {1303, 423}},
    {U":;Жж", {1429, 422}},
    {U"\"'Ээ", {1552, 420}},
    {U"ZzЯя", {377, 553}},
    {U"XxЧч", {500, 552}},
    {U"CcСс", {623, 551}},
    {U"VvМм", {746, 549}},
    {U"BbИи", {870, 548}},
    {U"NnТт", {993, 547}},
    {U"MmЬь", {1118, 546}},
    {U",<Бб", {1243, 545}},
    {U".>Юю", {1368, 543}},
    {U"/?", {1493, 542}},
    {U" ", {910, 678}},
}};

// Direct Unicode lookup: ASCII and Russian letters all fall in this range.
inline constexpr std::size_t codepointLimit = 0x0452;
inline constexpr auto keyIndex = [] {
    std::array<std::int16_t, codepointLimit> result{};
    result.fill(-1);
    for (std::size_t i = 0; i < keys.size(); ++i) {
        for (char32_t c : keys[i].characters) {
            if (c >= result.size() || result[c] != -1)
                throw "Invalid or duplicate keyboard character";
            result[c] = static_cast<std::int16_t>(i);
        }
    }
    return result;
}();

[[nodiscard]] constexpr int index(char32_t c) noexcept {
    return c < keyIndex.size() ? keyIndex[c] : -1;
}

[[nodiscard]] constexpr const Point* position(char32_t c) noexcept {
    const int i = index(c);
    return i < 0 ? nullptr : &keys[static_cast<std::size_t>(i)].position;
}

inline constexpr auto squaredDistances = [] {
    std::array<std::array<double, keys.size()>, keys.size()> result{};
    for (std::size_t i = 0; i < keys.size(); ++i) {
        for (std::size_t j = 0; j < keys.size(); ++j) {
            const double dx = keys[i].position.x - keys[j].position.x;
            const double dy = keys[i].position.y - keys[j].position.y;
            result[i][j] = dx * dx + dy * dy;
        }
    }
    return result;
}();

static_assert(position(U'g')->x == 804);
static_assert(index(U'g') == index(U'п'));
static_assert(index(U'☃') == -1);

} // namespace keyboard_layout

class KeyboardLut {
public:
    // C++20: usable in a constexpr initializer. For runtime construction,
    // use the standard library exp; constant evaluation uses a portable exp.
    constexpr explicit KeyboardLut(double sigmaPx,
                                   double sameKeyFactor = 0.8,
                                   double crossScriptFactor = 0.0)
        : sameKeyFactor_(sameKeyFactor), crossScriptFactor_(crossScriptFactor) {
        constexpr double max = std::numeric_limits<double>::max();
        if (!(sigmaPx > 0.0 && sigmaPx <= max) ||
            !(sameKeyFactor >= 0.0 && sameKeyFactor <= 1.0) ||
            !(crossScriptFactor >= 0.0 && crossScriptFactor <= 1.0))
            throw std::invalid_argument("Invalid keyboard similarity parameters");

        for (std::size_t i = 0; i < width; ++i) {
            values_[i][i] = 1.0;
            for (std::size_t j = i + 1; j < width; ++j) {
                // Avoid squaring sigma itself (which may under/overflow).
                // All v4 trained sigma values are in [15, 100] pixels.
                const double scaled = sigmaPx < 0.01 ? 1500.0
                    : keyboard_layout::squaredDistances[i][j] / sigmaPx / sigmaPx;
                const double x = -0.5 * scaled;
                const double value = std::is_constant_evaluated()
                    ? expNegative(x) : std::exp(x);
                values_[i][j] = values_[j][i] = value;
            }
        }
    }

    [[nodiscard]] double get(char32_t a, char32_t b) const noexcept;

private:
    static constexpr std::size_t width = keyboard_layout::keys.size();
    std::array<std::array<double, width>, width> values_{};
    double sameKeyFactor_;
    double crossScriptFactor_;

    // Portable constexpr exp for nonpositive x. Reduce to [-0.5, 0],
    // evaluate Taylor polynomial, then repeatedly square.
    // std::exp is not required to be constexpr until C++26.
    static constexpr double expNegative(double x) noexcept {
        if (x <= -750.0) return 0.0;
        unsigned reductions = 0;
        while (x < -0.5) { x *= 0.5; ++reductions; }
        double sum = 1.0, term = 1.0;
        for (unsigned k = 1; k <= 18; ++k) {
            term *= x / static_cast<double>(k);
            sum += term;
        }
        while (reductions > 0) { sum *= sum; --reductions; }
        return sum;
    }
};

} // namespace firshell
