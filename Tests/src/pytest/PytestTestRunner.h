// PytestTestRunner.h

#ifndef PYTEST_TEST_RUNNER_H
#define PYTEST_TEST_RUNNER_H

#include "PytestRunner.h"
#include "TestModel.hpp"
#include "test/FrameRenderer.h"
#include "test/Terminal.h"

#include <vector>

namespace test::pytest
{
class PytestTestRunner
{
public:
    PytestTestRunner(test::Terminal& terminal, test::FrameRenderer& renderer, PytestRunner& runner);

    void run(const std::vector<TestInfo>& tests);

private:
    test::Terminal& terminal;
    test::FrameRenderer& renderer;
    PytestRunner& runner;
};
}

#endif // PYTEST_TEST_RUNNER_H
