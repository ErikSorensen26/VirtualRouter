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
 * @brief A colour a run of text may be drawn in, as either a real ANSI code or a terminal-default marker.
 * @ingroup CLI_RUNTIME
 *
 * The eight base colours and their bright variants carry the actual ANSI SGR code as their value, sent as written
 * by ConsoleController::print(). TERMINAL, PROMPT and NONE carry no ANSI code at all: the console recognizes them
 * and emits nothing for the colour, leaving the terminal's own default. The distinction between TERMINAL and
 * PROMPT exists only for a consumer such as rest::RestConsole that wants to keep ordinary output text but drop
 * the interactive prompt.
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

    TERMINAL, ///< Ordinary output text in the terminal's own default colour; carries no ANSI code.
    PROMPT,   ///< The interactive prompt's colour; carries no ANSI code, and is what a non-interactive console drops.

    NONE = 0, ///< No colour named at all, same as leaving the field at its default.
};

/// @brief A text attribute, one bit in a Style's modifier set; COUNT is the number of attributes, not a value.
enum class Modifier
{
    BOLD, FAINT, ITALIC, UNDERLINE,
    S_BLINK, F_BLINK, REVERSE, STRIKE,
    COUNT
};

/// @brief How a run of text is drawn: text colour (@c color), background colour (@c fg, sent as the ANSI +10 code) and attributes.
struct Style
{
    Color color = Color::NONE;
    Color fg = Color::NONE;
    types::EnumBitMap<Modifier> modifiers;
    friend constexpr bool operator==(const Style&, const Style&) noexcept = default;
};

} // namespace cli

#endif // CLI_STYLE_HPP
