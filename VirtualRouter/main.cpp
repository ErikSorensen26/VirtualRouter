#include "Interface.h"
#include "Terminal.h"
#include "Configs.h"

#include "Background/Egress.h"

Functions* function = Functions::getInstance();



int main() {


    Terminal* terminal = new Terminal();
    while (true) {
        terminal->Input();
    }
    delete terminal;

    std::string bin;
    std::cin >> bin;
    return 0;
}

