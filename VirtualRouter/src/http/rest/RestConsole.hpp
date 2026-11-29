/**
 * @file RestConsole.hpp
 * @brief A ConsoleController that collects a session's output as plain text instead of drawing it.
 * @ingroup HTTP_REST
 */

#ifndef REST_CONSOLE_HPP
#define REST_CONSOLE_HPP

#include <limits>
#include <string>

#include "cli/terminal/ConsoleController.hpp"

namespace rest
{
/**
 * @brief A console that collects what a CLI session prints as plain text, for the REST API to return.
 * @ingroup HTTP_REST
 *
 * Drops the prompt and every cursor and screen operation, since there is no screen, and keeps everything else
 * until take() reads it. Reports a very wide terminal so the CLI never wraps a reply. One console serves one
 * request and is not thread-safe.
 */
class RestConsole : public cli::ConsoleController
{
public:
    using cli::ConsoleController::print;

    /**
     * @brief Appends @p str to the collected output unless it is the prompt.
     *
     * The prompt is for a person at a screen. Text in the terminal's default colour (Color::TERMINAL) is ordinary
     * output and is kept, so only Color::PROMPT is dropped.
     *
     * @param str   Text the session printed.
     * @param style Its style; only the colour is looked at.
     */
    void print(const std::string& str, cli::Style style = {}) override
    {
        if (style.color == cli::Color::PROMPT) return;
        buffer += str;
    }

    /**
     * @brief Returns everything collected since the last call and empties the buffer.
     *
     * Carriage returns are removed so the text has plain '\n' line ends.
     *
     * @return The collected output.
     */
    std::string take()
    {
        std::string out;
        out.reserve(buffer.size());
        for (size_t i = 0; i < buffer.size(); ++i)
        {
            if (buffer[i] == '\r') continue;
            out.push_back(buffer[i]);
        }
        buffer.clear();
        return out;
    }

    void clearScreen() override {}
    void enableLineWrapping() override {}
    void clearLineAfterCursor() override {}
    void saveCursorPosition() override {}
    void restoreCursorPosition() override {}
    void moveCursorToStart() override {}
    void moveCursorLeft(size_t) override {}
    void moveCursorRight(size_t) override {}
    void beep() override {}
    void flush() override {}
    cli::CursorPosition getCursorPosition() override { return cli::CursorPosition{}; }

    /**
     * @brief Reports a terminal wide enough that the CLI never wraps a reply.
     * @return 4096, narrow enough that the CLI still sizes its line buffers sensibly.
     */
    size_t getTerminalWidth() override { return 4096; }

private:
    std::string buffer;
};
}

#endif // REST_CONSOLE_HPP
