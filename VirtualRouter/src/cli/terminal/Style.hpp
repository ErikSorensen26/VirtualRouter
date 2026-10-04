/**
 * @file Style.hpp
 * @brief Terminal colour and text-attribute value types.
 * @ingroup CLI_RUNTIME
 *
 * Split out of ConsoleController.hpp so that callers which only describe how
 * text should look -- the show builders in registry/action, above all -- need
 * not pull in the controller itself, with its termios and ioctl baggage.
 */

#ifndef CLI_STYLE_HPP
#define CLI_STYLE_HPP

#include <cstdint>

#include "types/EnumBitMap.hpp"

namespace cli
{

/**
 * @enum Color
 * @brief Represents all available terminal colors.
 */
enum class Color : uint8_t
{
    BLACK = 30,
    RED = 31,
    GREEN = 32,
    YELLOW = 33,
    BLUE = 34,
    MAGENTA = 35,
    CYAN = 36,
    WHITE = 37,

    BRIGHT_BLACK = 90,
    BRIGHT_RED = 91,
    BRIGHT_GREEN = 92,
    BRIGHT_YELLOW = 93,
    BRIGHT_BLUE = 94,
    BRIGHT_MAGENTA = 95,
    BRIGHT_CYAN = 96,
    BRIGHT_WHITE = 97,

    TERMINAL,
    PROMPT,

    NONE = 0,
};

/**
 * TODO add doxy comment
 */
enum class Modifier
{
    BOLD, FAINT, ITALIC, UNDERLINE,
    S_BLINK, F_BLINK, REVERSE, STRIKE,
    COUNT
};

/**
 * TODO add doxy comment
 */
struct Style
{
    Color color = Color::NONE;
    Color fg = Color::NONE;
    types::EnumBitMap<Modifier> modifiers;
    friend constexpr bool operator==(const Style&, const Style&) noexcept = default;
};

} // namespace cli

#endif // CLI_STYLE_HPP
