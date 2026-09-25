#include <gtest/gtest.h>

#include "gtest/DefaultSuiteState.h"
#include "gtest/GtestModeState.h"
#include "gtest/GtestRegistry.h"
#include "gtest/GtestSelection.h"

#include "pytest/PytestProcess.h" // IWYU pragma: keep
#include "pytest/PytestRunner.h"
#include "pytest/PytestSelection.h"
#include "pytest/PytestTestRunner.h"
#include "pytest/PytestTree.h"

#include "test/FrameRenderer.h"
#include "test/Terminal.h"
#include "test/TestMenu.h"
#include "test/TestRunner.h"

#include <iostream>

#ifndef ROUTING_ROOT
#define ROUTING_ROOT "."
#endif
#ifndef ROUTING_BACKEND_DIR
#define ROUTING_BACKEND_DIR "."
#endif

const std::string stateDir = ".";
const std::string defaultSuitePath = stateDir + "/.default_suite";
const std::string testModePath = stateDir + "/.test_mode_state";

std::string routingGroupName()
{
    std::string root = ROUTING_ROOT;

    while (!root.empty() && root.back() == '/')
        root.pop_back();

    const std::size_t lastSlash = root.find_last_of('/');
    const std::string parent = lastSlash == std::string::npos ? "" : root.substr(0, lastSlash);

    const std::size_t parentSlash = parent.find_last_of('/');
    return parentSlash == std::string::npos ? parent : parent.substr(parentSlash + 1);
}

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);

    test::gtest::DefaultSuiteState defaultSuiteState(defaultSuitePath);
    test::gtest::GtestModeState modeState(testModePath);
    test::gtest::GtestRegistry registry;

    registry.build();

    std::string defaultFilter;

    if (defaultSuiteState.load(defaultFilter))
    {
        ::testing::GTEST_FLAG(filter) = defaultFilter;
        return ::testing::UnitTest::GetInstance()->Run();
    }

    test::gtest::GtestSelection gtestSelection(registry, defaultSuiteState, modeState);

    test::pytest::PytestRunner pytestRunner(ROUTING_ROOT, "python3", ROUTING_BACKEND_DIR);
    test::pytest::PytestTree pytestTree;

    try
    {
        pytestTree.build(pytestRunner.collect(), routingGroupName());
    }
    catch (const std::exception& e)
    {
        std::cerr << "[TestSelection] skipping " << routingGroupName() << " pytest tests: " << e.what() << "\n";
    }

    test::pytest::PytestSelection pytestSelection(pytestTree);

    test::Terminal terminal;
    test::FrameRenderer renderer;
    test::TestRunner gtestRunner(terminal, renderer);
    test::pytest::PytestTestRunner pytestTestRunner(terminal, renderer, pytestRunner);

    test::TestMenu menu(gtestSelection, pytestSelection, terminal, renderer, gtestRunner, pytestTestRunner);

    return menu.run();
}
