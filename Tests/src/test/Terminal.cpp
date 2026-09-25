// Terminal.cpp

#include "Terminal.h"

#include <iostream>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>

namespace test
{
int Terminal::getHeight() const
{
    struct winsize windowSize {};

    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &windowSize) == -1)
        return 24;

    return windowSize.ws_row;
}

void Terminal::setRawMode(bool enable)
{
    static struct termios oldTerminal {};
    static bool initialized = false;

    if (enable)
    {
        struct termios rawTerminal {};

        if (tcgetattr(STDIN_FILENO, &oldTerminal) == -1)
            return;

        initialized = true;

        rawTerminal = oldTerminal;
        rawTerminal.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO));

        tcsetattr(STDIN_FILENO, TCSANOW, &rawTerminal);
    }
    else if (initialized)
    {
        tcsetattr(STDIN_FILENO, TCSANOW, &oldTerminal);
    }
}

char Terminal::readKey() const
{
    char key = '\0';

    if (read(STDIN_FILENO, &key, 1) == -1)
        return '\0';

    return key;
}

void Terminal::clearScreen(int lines) const
{
    if (lines <= 0)
        return;

    std::cout << "\033[2J\033[H";

    for (int i = 0; i < lines; ++i)
        std::cout << "\033[K\n";

    std::cout << "\033[H";
}

void Terminal::hideCursor() const
{
    std::cout << "\033[?25l" << std::flush;
}

void Terminal::showCursor() const
{
    std::cout << "\033[?25h" << std::flush;
}

void Terminal::clear() const
{
    std::cout << "\033[2J\033[H" << std::flush;
}

void Terminal::waitForEnter() const
{
    char key = '\0';

    do
    {
        if (read(STDIN_FILENO, &key, 1) == -1)
            return;
    }
    while (key != '\n' && key != '\r');
}
}
