// TestMenu.h

#ifndef TEST_MENU_H
#define TEST_MENU_H

#include "gtest/GtestSelection.h"
#include "pytest/PytestSelection.h"
#include "pytest/PytestTestRunner.h"
#include "TestRunner.h"
#include "Terminal.h"
#include "FrameRenderer.h"

#include <string>
#include <vector>

namespace test
{
class TestMenu
{
public:
    TestMenu(
        gtest::GtestSelection& gtestSelection, pytest::PytestSelection& pytestSelection,
        Terminal& terminal, FrameRenderer& renderer,
        TestRunner& gtestRunner, pytest::PytestTestRunner& pytestRunner
    );

    int run();

private:
    struct Row
    {
        bool isPytest;
        int index;
    };

    void rebuildRows();
    void render();
    void handleKey(char key);
    void runCurrent();
    void runRange();

    gtest::GtestSelection& gtestSelection;
    pytest::PytestSelection& pytestSelection;
    Terminal& terminal;
    FrameRenderer& renderer;
    TestRunner& gtestRunner;
    pytest::PytestTestRunner& pytestRunner;

    std::vector<Row> rows;
    int cursorIndex = 0;
};
}

#endif // TEST_MENU_H
