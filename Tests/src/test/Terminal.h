// Terminal.h

#ifndef TERMINAL_H
#define TERMINAL_H

namespace test
{
class Terminal
{
public:
    int getHeight() const;

    void setRawMode(bool enable);

    char readKey() const;

    void clearScreen(int lines) const;

    void hideCursor() const;
    void showCursor() const;
    void clear() const;

    void waitForEnter() const;
};
}

#endif // TERMINAL_H
