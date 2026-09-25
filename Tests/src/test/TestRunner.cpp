// TestRunner.cpp

#include "TestRunner.h"
#include <gtest/gtest.h>
#include <iostream>

namespace test
{
TestRunner::TestRunner(Terminal& terminal, FrameRenderer& renderer)
    : terminal(terminal), renderer(renderer)
{}

void TestRunner::run(const std::string& filter)
{
    terminal.setRawMode(false);
    terminal.showCursor();
    terminal.clear();

    ::testing::GTEST_FLAG(filter) = filter;
    ::testing::UnitTest::GetInstance()->Run();

    std::cout << "\nPress enter to continue...";
    std::cout.flush();

    terminal.waitForEnter();

    renderer.reset();
    terminal.clear();
    terminal.hideCursor();
}
}
