#pragma once

#include "Configs.h"


using namespace std;

struct CursorPosition {
	int row, col;
};

class Console : public Configs {
public:
    Console();
    string input();

    bool insert = false;
    size_t cursorPos = false;

    int initialLineLength;
    int maxCommandLength;

    string nextLine;
    string lastCommand;

    uint8_t historyIndex = 0;

    vector<string> history{};

    void moveCursorLeft(int steps);
    void moveCursorRight(int steps);
    void moveCursorUp(int steps);
    void moveCursorDown(int steps);
    string getHistory(bool& his);
    void clearCurrentLine(string& input, string& nextLine);
    int getTerminalWidth();
    void clearLineAfterCursor();

#ifdef _WIN32
    COORD getCursorPosition();
    COORD startPos = getCursorPosition();
#else
    CursorPosition getCursorPosition();
    int kbhit();
    CursorPosition startPos = getCursorPosition();
#endif

private:

    void printString(string& str);

    vector<string> autocompleteOptions {"end", "exit"};

};
