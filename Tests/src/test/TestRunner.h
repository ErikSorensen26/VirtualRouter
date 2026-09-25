// TestRunner.h

#ifndef TEST_RUNNER_H
#define TEST_RUNNER_H

#include "FrameRenderer.h"
#include "Terminal.h"

#include <string>

namespace test
{
class TestRunner
{
public:
    TestRunner(Terminal& terminal, FrameRenderer& renderer);

    void run(const std::string& filter);

private:
    Terminal& terminal;
    FrameRenderer& renderer;
};
}

#endif // TEST_RUNNER_H
