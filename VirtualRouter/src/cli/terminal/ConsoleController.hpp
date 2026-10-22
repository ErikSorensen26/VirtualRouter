/**
 * @file ConsoleController.hpp
 * @brief Console control interface: terminal output, colors, and cursor manipulation.
 * @ingroup CLI_RUNTIME
 */

#ifndef CONSOLE_CONTROLLER_HPP
#define CONSOLE_CONTROLLER_HPP

#include <concepts>
#include <string>
#include <iostream>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <Mock.hpp>

#include "types/EnumBitMap.hpp"
#include "cli/terminal/Style.hpp"

#ifndef ENABLE_CUSTOM_CONSOLE
#define ENABLE_CUSTOM_CONSOLE 1
#endif

#if defined(ENABLE_MOCK) || ENABLE_CUSTOM_CONSOLE
    #define CONSOLE_MOCK virtual
#else
    #define CONSOLE_MOCK
#endif

namespace
{
inline constexpr struct LUT
{
    std::array<char, 3840> data{};
    std::array<uint8_t, 256> lengths{};
    constexpr LUT()
    {
        for (size_t m = 0; m < 256; ++m)
        {
            const size_t offset = m * 15;
            size_t len = 0;
            for (size_t i = 0; i < 8; ++i)
            {
                if ((m >> i) & 1)
                {
                    if (len != 0) data[offset + len++] = ';';
                    const size_t pos = i + 1;
                    data[offset + len++] = static_cast<char>('0' + (pos == 8 ? 9 : pos));
                }
            }
            lengths[m] = static_cast<uint8_t>(len);
        }
    }
    constexpr std::string_view operator[](size_t m) const
    {
        return {data.data() + m * 15, lengths[m]};
    }
} lut;
}

namespace cli
{

/**
 * @struct CursorPosition
 * @brief Represents the cursor's position in terms of row and column.
 */
struct CursorPosition 
{
    int row = 0; ///< The row position of the cursor.
    int col = 0; ///< The column position of the cursor.
};

/**
 * @brief Writes to the terminal with ANSI escapes; the base for every console a session can run on.
 * @ingroup CLI_RUNTIME
 *
 * Every operation is virtual when mocking is enabled, so tests and non-terminal front ends (see rest::RestConsole)
 * replace the output without touching the CLI. The cursor query reads from stdin, so it is only for a real terminal.
 */
class ConsoleController
{
public:
    CONSOLE_MOCK ~ConsoleController() = default;

    CONSOLE_MOCK void clearScreen()
    {
        print("\033[2J\033[H"); // ANSI escape to clear screen and move cursor to home
    }

    CONSOLE_MOCK void enableLineWrapping()
    {
        print("\033[?7h"); // Enable line wrapping
    }

    CONSOLE_MOCK void clearLineAfterCursor()
    {
        print("\033[K"); // Clear from cursor to end of line
    }

    CONSOLE_MOCK void saveCursorPosition()
    {
        print("\033[s"); // Save cursor position
    }

    CONSOLE_MOCK void restoreCursorPosition()
    {
        print("\033[u"); // Restore cursor position
    }
    CONSOLE_MOCK void moveCursorToStart()
    {
        print("\033[1G");
    }

    CONSOLE_MOCK void moveCursorLeft(size_t count)
    {
        if (count > 0) {
            print("\033[" + std::to_string(count) + "D"); // Move cursor left
        }
    }

    CONSOLE_MOCK void moveCursorRight(size_t count)
    {
        if (count > 0) {
            print("\033[" + std::to_string(count) + "C"); // Move cursor right
        }
    }

    template <std::same_as<Color> C>
    void print(const std::string& str, C color)
    {
        print(str, Style{.color = color, .fg = Color::NONE, .modifiers = {}});
    }

    CONSOLE_MOCK void print(const std::string& str, Style style = {})
    {
        // TERMINAL and PROMPT are the terminal's own default colour, not ANSI codes
        const auto isPlain = [](Color c) { return c == Color::NONE || c == Color::TERMINAL || c == Color::PROMPT; };
        std::string ansi = "\033[";
        ansi += lut[style.modifiers.raw()];
        bool hasModifiers = (style.modifiers.raw() != 0);
        if (!isPlain(style.fg))
        {
            if (hasModifiers) ansi += ";";
            ansi += std::to_string(static_cast<uint8_t>(style.fg) + 10);
            hasModifiers = true;
        }
        if (!isPlain(style.color))
        {
            if (hasModifiers) ansi += ";";
            ansi += std::to_string(static_cast<uint8_t>(style.color));
        }
        ansi += "m";
        ansi += str;
        ansi += "\033[m";
        std::cout << ansi;
    }

    CONSOLE_MOCK void flush()
    {
        std::cout.flush();
    }

    CONSOLE_MOCK CursorPosition getCursorPosition()
    {
        CursorPosition pos{-1, -1};
        termios orig, raw;
        tcgetattr(STDIN_FILENO, &orig); // Save original state
        raw = orig;

        // Turn off canonical & echo
        raw.c_lflag &= static_cast<unsigned int>(~(ICANON | ECHO));
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);

        // Ask terminal for position
        std::cout << "\033[6n";
        std::cout.flush();

        char buf[32];
        size_t i = 0;
        while (i < sizeof(buf) - 1)
        {
            if (read(STDIN_FILENO, buf + i, 1) != 1)
                break;
            if (buf[i] == 'R')
                break;
            i++;
        }
        buf[i] = '\0';

        // Restore terminal
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig);

        // Parse row, col from e.g. "/033[12;40R"
        if (buf[0] == '\033' && buf[1] == '[')
            std::sscanf(buf, "\033[%d;%dR", &pos.row, &pos.col);
        return pos;
    }

    CONSOLE_MOCK size_t getTerminalWidth()
    {
        if (terminalWidthOverride > 0) return terminalWidthOverride;
        struct winsize w{};
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &w) != 0) return 80;
        return w.ws_col > 0 ? w.ws_col : 80;
    }

    void setTerminalWidth(size_t w)
    {
        terminalWidthOverride = w;
    }

private:
    size_t terminalWidthOverride = 0;

    CONSOLE_MOCK void beep()
    {
        std::cout << "\a"; // ASCII Bell character
    }
};
}

#endif
