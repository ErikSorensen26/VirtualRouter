#include <Console.h>


Console::Console() : Configs() {
    history.push_back("");
    int busahd = 0;

#ifdef __linux__
    system("clear");
#else
#endif
}

void Console::clearLineAfterCursor() {
    for (int ch = 0; maxCommandLength < ch; ch++) {
        cout << " ";
    }
}

#ifdef _WIN32
COORD Console::getCursorPosition() {
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi);
    COORD pos = csbi.dwCursorPosition;
    return pos;
}
#else
CursorPosition Console::getCursorPosition() {
    CursorPosition pos;
    termios orig_termios;
    tcgetattr(STDIN_FILENO, &orig_termios);
    termios raw = orig_termios;
    raw.c_lflag &= ~(ECHO | ICANON);
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
    std::cout << "\033[6n";
    std::cout.flush();
    char buf[32];
    unsigned int i = 0;
    while (i < sizeof(buf) - 1) {
        if (read(STDIN_FILENO, buf + i, 1) != 1) {
            break;
        }
        if (buf[i] == 'R') {
            break;
        }
        i++;
    }
    buf[i] = '\0';
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_termios);
    if (buf[0] == '\033' && buf[1] == '[') {
        sscanf(buf, "\033[%d;%dR", &pos.row, &pos.col);
    } else {
        pos.row = -1;
        pos.col = -1;
    }
    return pos;
}

int Console::kbhit() {
    struct termios oldt, newt;
    int ch;
    int oldf;

    tcgetattr(STDIN_FILENO, &oldt);
    newt = oldt;
    newt.c_lflag &= ~(ICANON | ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &newt);
    oldf = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, oldf | O_NONBLOCK);

    ch = getchar();

    tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
    fcntl(STDIN_FILENO, F_SETFL, oldf);

    if(ch != EOF) {
        ungetc(ch, stdin);
        return 1;
    }

    return 0;
}

#endif

int Console::getTerminalWidth() {
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi);
    int columns = csbi.srWindow.Right - csbi.srWindow.Left + 1;
    return columns;
#else
    struct winsize w;
    ioctl(STDOUT_FILENO, TIOCGWINSZ, &w);
    return w.ws_col;
#endif
}

void Console::moveCursorLeft(int steps) {
#ifdef _WIN32
    if (getCursorPosition().X == 0) {
        moveCursorUp(1);
        moveCursorRight(getTerminalWidth());
    } else {
        CONSOLE_SCREEN_BUFFER_INFO csbi;
        GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi);
        COORD pos = csbi.dwCursorPosition;
        pos.X = max(pos.X - steps, csbi.srWindow.Left);
        SetConsoleCursorPosition(GetStdHandle(STD_OUTPUT_HANDLE), pos);
    }
#else
    if (getCursorPosition().col == 1) {
        moveCursorUp(1);
        moveCursorRight(getTerminalWidth() - 1);
    } else {
        std::cout << "\033[" << steps << "D";
        //std::cout.flush();
    }
#endif
}

void Console::moveCursorRight(int steps) {
#ifdef _WIN32
    if (getCursorPosition().X == getTerminalWidth() - 1) {
        moveCursorLeft(getTerminalWidth() - 1);
        moveCursorDown(1);
    } else {
        CONSOLE_SCREEN_BUFFER_INFO csbi;
        GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi);
        COORD pos = csbi.dwCursorPosition;
        pos.X = min(pos.X + steps, csbi.srWindow.Right);
        SetConsoleCursorPosition(GetStdHandle(STD_OUTPUT_HANDLE), pos);
    }
#else
    if (getCursorPosition().col == getTerminalWidth()) {
        moveCursorLeft(getTerminalWidth());
        moveCursorDown(1);
    } else {
        std::cout << "\033[" << steps << "C";
        //std::cout.flush();
    }
#endif
}
void Console::moveCursorUp(int steps) {
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi);
    COORD pos = csbi.dwCursorPosition;
    pos.Y = max(pos.Y - steps, csbi.srWindow.Top);
    SetConsoleCursorPosition(GetStdHandle(STD_OUTPUT_HANDLE), pos);
#else
    if (steps > 0) {
        std::cout << "\033[" << steps << "A"; // Move up by 'steps' rows
        //std::cout.flush();
    }
#endif
}
void Console::moveCursorDown(int steps) {
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi);
    COORD pos = csbi.dwCursorPosition;
    pos.Y = min(pos.Y + steps, csbi.srWindow.Bottom);
    SetConsoleCursorPosition(GetStdHandle(STD_OUTPUT_HANDLE), pos);
#else
    if (steps > 0) {
        std::cout << "\033[" << steps << "B"; // Move down by 'steps' rows
        //std::cout.flush();
    }
#endif
}   

std::string Console::input() {
#ifdef _WIN32
    startPos = getCursorPosition();

    HANDLE hInput = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    GetConsoleMode(hInput, &mode);
    SetConsoleMode(hInput, mode & (~ENABLE_PROCESSED_INPUT));

    string input;

    DWORD read;
    INPUT_RECORD ir;
    DWORD written;

    nextLine = nextLine.substr(0, nextLine.size() - 1);

    for (char in : nextLine) {
        if (isprint(in)) {
            input.insert(cursorPos, 1, in); 
            ++cursorPos;
            cout << in;
            cout << input.substr(cursorPos);
            moveCursorLeft(input.length() - cursorPos);
        }
    }

    nextLine = "";

    while (true) {

        maxCommandLength = getTerminalWidth() - initialLineLength;

        ReadConsoleInput(hInput, &ir, 1, &read);

        if (ir.EventType == KEY_EVENT && ir.Event.KeyEvent.bKeyDown) {
            
            if (ir.Event.KeyEvent.uChar.AsciiChar == '?') {
                cout << "?";
                return input + "?";
            }
            if ((ir.Event.KeyEvent.dwControlKeyState & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) != 0) {
                int pos = cursorPos;
                switch (ir.Event.KeyEvent.wVirtualKeyCode) {
                    case VK_LEFT:
                        if (cursorPos > 0) {
                            for (int ch = (input.substr(0, pos)).size() - 1; ch >= 0; ch--) {
                                if (input[ch] != ' ') {
                                    --cursorPos;
                                    moveCursorLeft(1);
                                } else {
                                    break;
                                }
                            }
                        }
                        break;
                    case VK_RIGHT:
                        if (cursorPos < input.length()) {
                            for (char ch : input.substr(pos)) {
                                if (ch != ' ') {
                                    ++cursorPos;
                                    moveCursorRight(1);
                                } else {
                                    break;
                                }
                            }
                        }
                        break;
                }
            }

            switch (ir.Event.KeyEvent.wVirtualKeyCode) {
                case VK_TAB: // Tab key
                    {   
                        return input + "\t";
                    }
                    break;
                case VK_RETURN:
                    {   
                        if (input != lastCommand && input != "") {
                            history.insert(history.end() - 1, input);
                        }
                        historyIndex = history.size() - 1;
                        lastCommand = input;
                        return input;
                    }
                    break;
                case VK_BACK:
                    if (cursorPos > 0) {
                        moveCursorLeft(1);
                        cursorPos--;
                        input.erase(cursorPos, 1);
                        int line = getCursorPosition().Y;
                        int siz = input.substr(cursorPos).size();
                        std::cout << input.substr(cursorPos) << " ";
                        while ((cursorPos + initialLineLength) % getTerminalWidth() != getCursorPosition().X || getCursorPosition().Y != line) {
                            moveCursorLeft(1);
                        }
                    }
                    break;
                case VK_DELETE:
                    if (cursorPos >= 0 && cursorPos < input.size()) {
                        input.erase(cursorPos, 1);
                        int siz = input.substr(cursorPos).size();
                        int line = getCursorPosition().Y;
                        std::cout << input.substr(cursorPos) << " ";
                        while ((cursorPos + initialLineLength) % getTerminalWidth() != getCursorPosition().X || getCursorPosition().Y != line) {
                            moveCursorLeft(1);
                        }
                    }
                    break;
                case VK_LEFT:
                    if (cursorPos > 0) {
                        --cursorPos;
                        moveCursorLeft(1);
                    }
                    break;
                case VK_RIGHT:
                    if (cursorPos < input.length()) {
                        ++cursorPos;
                        moveCursorRight(1);
                    }
                    break;
                case VK_UP:
                    {
                        if (historyIndex != 0) {
                            bool his = true;
                            nextLine = getHistory(his);
                            clearCurrentLine(input, nextLine);
                            input = nextLine;
                            nextLine = "";
                        }
                    }
                    break;
                case VK_DOWN:
                    {
                        bool his = false;
                        nextLine = getHistory(his);
                        clearCurrentLine(input, nextLine);
                        input = nextLine;
                        nextLine = "";
                    }
                    break;
                case VK_INSERT:
                    if (insert) {
                        insert = false;
                    } else {
                        insert = true;
                    }
                    break;
                default:
                    int pos = getCursorPosition().X;
                    bool isEnd = false;
                    if (getCursorPosition().X == getTerminalWidth() - 1) {
                        isEnd = true;
                    }
                    if (insert && cursorPos != input.size()) {
                        cout << ir.Event.KeyEvent.uChar.AsciiChar;
                        cursorPos++;
                        input[cursorPos] = ir.Event.KeyEvent.uChar.AsciiChar;
                    } else if (ir.Event.KeyEvent.uChar.AsciiChar) {
                        input.insert(cursorPos, 1, ir.Event.KeyEvent.uChar.AsciiChar); 
                        ++cursorPos;
                        cout << ir.Event.KeyEvent.uChar.AsciiChar;
                        string str1 = input.substr(cursorPos);
                        printString(str1);
                        if (isEnd && cursorPos - input.length() == 0) {
                        } else {
                            for (int num = 0; num < input.length() - cursorPos; num++) {
                                moveCursorLeft(1);
                            }
                        }
                        if (getCursorPosition().X == pos) {
                            moveCursorRight(1);
                        }
                    }
                    break;
            }
        }
    }

    SetConsoleMode(hInput, mode);
    return input;
#else
    //string command;
    //cin >> command;
    //return command;

    startPos = getCursorPosition();
    
    char hInput;
    bool ctrlPressed = false;

    int cursorPos = 0;
    string input;

    nextLine = nextLine.substr(0, nextLine.size() - 1);

    for (char in : nextLine) {
        if (isprint(in)) {
            input.insert(cursorPos, 1, in); 
            ++cursorPos;
            cout << in;
            cout << input.substr(cursorPos);
            moveCursorLeft(input.length() - cursorPos - 1);
        }
    }

    nextLine = "";
    

    while (true) {
        maxCommandLength = getTerminalWidth() - initialLineLength;

        if (kbhit()) {
            hInput = getchar();
            //std::cout << "Character '" << hInput << "' in hexadecimal: 0x" << std::setfill('0') << std::setw(2) << std::hex << static_cast<unsigned int>(static_cast<unsigned char>(hInput)) << std::endl;
            switch (hInput) {
                case '\x3f':
                    {
                        cout << "?";
                        return input + "?";
                    }
                case '\x09':
                    {
                        return input + "\t";
                    }
                case '\x0a':
                    {
                        if (input != lastCommand && input != "") {
                            history.insert(history.end() - 1, input);
                        }
                        historyIndex = history.size() - 1;
                        lastCommand = input;
                        return input;
                    }
                case '\x7f':
                    if (cursorPos > 0) {
                        cursorPos--;
                        moveCursorLeft(1);
                        input.erase(cursorPos, 1);
                        int line = getCursorPosition().row;
                        int siz = input.substr(cursorPos).size();
                        cout << "\33[s";
                        cout << input.substr(cursorPos) << " ";
                        cout <<"\33[u";
                        //while ((cursorPos + initialLineLength) % getTerminalWidth() != getCursorPosition().col || getCursorPosition().row != line) {
                        //    moveCursorLeft(1);
                        //}
                        
                    }
                    break;
                case '\x7e':
                    if (cursorPos <= 0 && cursorPos < input.size()) {
                        input.erase(cursorPos, 1);
                        int siz = input.substr(cursorPos).size();
                        int line = getCursorPosition().row;
                        cout << "\33[s";
                        cout << input.substr(cursorPos) << " ";
                        cout <<"\33[u";
                        //while ((cursorPos + initialLineLength) % getTerminalWidth() != getCursorPosition().col || getCursorPosition().row != line) {
                        //    moveCursorLeft(1);
                        //}
                    }
                    break;
                case '\x1b':
                    {
                        if (getchar() == '[') {
                            char nextch = getchar();
                            if (nextch == 'C') {
                                if (cursorPos < input.length()) {
                                    ++cursorPos;
                                    moveCursorRight(1);
                                }
                            } else if (nextch == 'D') {
                                if (cursorPos > 0) {
                                    --cursorPos;
                                    moveCursorLeft(1);
                                }
                            } else if (nextch == 'A') {
                                if (historyIndex != 0) {
                                    bool his = true;
                                    nextLine = getHistory(his);
                                    clearCurrentLine(input, nextLine);
                                    input = nextLine;
                                    nextLine = "";
                                }
                            } else if (nextch == 'B') {
                                bool his = false;
                                nextLine == getHistory(his);
                                clearCurrentLine(input, nextLine);
                                input = nextLine;
                                nextLine = "";
                            } else if (nextch == '1') {
                                int pos = cursorPos;
                                nextch = getchar();
                                if (nextch == ';') {
                                    nextch = getchar();
                                    if (nextch == '5') {
                                        nextch == getchar();
                                        if (nextch == 'C') {
                                            if (cursorPos < input.length()) {
                                                for (char ch : input.substr(pos)) {
                                                    if (ch != ' ') {
                                                        ++cursorPos;
                                                        moveCursorRight(1);
                                                    } else {
                                                        break;
                                                    }
                                                }
                                            }
                                        } else if (nextch == 'D') {
                                            if (cursorPos < input.length()) {
                                                for (char ch : input.substr(pos)) {
                                                    if (ch != ' ') {
                                                        --cursorPos;
                                                        moveCursorLeft(1);
                                                    } else {
                                                        break;
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            } else if (nextch == '2') {
                                if (insert) {
                                    insert = false;
                                } else {
                                    insert = true;
                                }
                            }
                        }
                    }
                    break;
                default:
                    if (isprint(hInput)) {
                        int pos = getCursorPosition().col;
                        bool isEnd = false;
                        if (getCursorPosition().col == getTerminalWidth()) {
                            isEnd = true;
                        }
                        if (insert && cursorPos != input.size()) {
                            cout << hInput;
                            cursorPos++;
                            input[cursorPos] = hInput;
                        } else if (isprint(hInput)) {
                            input.insert(cursorPos, 1, hInput);
                            ++cursorPos;
                            cout << hInput;
                            string str1 = input.substr(cursorPos);
                            cout << "\33[s";
                            printString(str1);
                            cout << "\33[u";
                            if (isEnd) {
                                moveCursorRight(1);
                            }
                            
                            //if (getCursorPosition().col == cursorPos + initialLineLength) {
                            //    moveCursorRight(1);
                            //}
                            //if (getCursorPosition().col == 1) {
                            //    moveCursorLeft(1);
                            //}
                        }
                    }
                    break;
            }
            cout.flush();
        }
    }
    return input;
#endif
}

std::string Console::getHistory(bool& his) {
    if (his) {
        if (historyIndex != 0) {
            historyIndex--;
            return history[historyIndex];
        }
    }
    if (!his) {
        if (historyIndex != history.size() - 1) {
            historyIndex++;
            return history[historyIndex];
        }
    }
    return history[historyIndex];
}

void Console::clearCurrentLine(string& input, string& nextLine) {
#ifdef _WIN32
    while (cursorPos != input.size()) {
        moveCursorRight(1);
        cursorPos++;
    };
    while (startPos.X != getCursorPosition().X || startPos.Y != getCursorPosition().Y) {
        if (getCursorPosition().X != 0) {
            moveCursorLeft(1);
            cout << " ";
            moveCursorLeft(1);
        } else {
            moveCursorLeft(1);
            cout << " ";
        }
    }
    cursorPos = 0;
    for (char ch : nextLine) {
        cout << ch;
        cursorPos++;
    }
#else
    while (cursorPos != input.size()) {
        moveCursorRight(1);
        cursorPos++;
    };
    while (startPos.col != getCursorPosition().col || startPos.row != getCursorPosition().row) {
        if (getCursorPosition().row != 0) {
            moveCursorLeft(1);
            cout << " ";
            moveCursorLeft(1);
        } else {
            moveCursorLeft(1);
            cout << " ";
        }
    }
    cursorPos = 0;
    for (char ch : nextLine) {
        cout << ch;
        cursorPos++;
    }
#endif
}
 
void Console::printString(string& string) {
    for (char ch : string) {
        cout << ch;
    }
}