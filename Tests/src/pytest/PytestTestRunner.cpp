// PytestTestRunner.cpp

#include "PytestTestRunner.h"

#include <iostream>

namespace test::pytest
{
PytestTestRunner::PytestTestRunner(test::Terminal& terminal, test::FrameRenderer& renderer, PytestRunner& runner)
    : terminal(terminal), renderer(renderer), runner(runner)
{}

void PytestTestRunner::run(const std::vector<TestInfo>& tests)
{
    terminal.setRawMode(false);
    terminal.showCursor();
    terminal.clear();

    runner.runInteractivePassthrough(tests);

    std::cout << "\nPress enter to continue...";
    std::cout.flush();

    terminal.waitForEnter();

    renderer.reset();
    terminal.clear();
    terminal.hideCursor();
}
}
