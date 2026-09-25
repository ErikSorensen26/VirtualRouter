// PytestRunner.h

#ifndef PYTEST_RUNNER_H
#define PYTEST_RUNNER_H

#include "TestModel.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace test::pytest
{
class PytestProcess;

class PytestRunner
{
public:
    using TestStartedCallback =
        std::function<void(const TestInfo&)>;

    using TestFinishCallback =
        std::function<void(const TestResult&)>;

    explicit PytestRunner(
        std::string root = ".",
        std::string pythonExec = "python3",
        std::string backendDir = "."
    );

    TestCollection collect(const std::vector<std::string>& pytestArguments = {});

    std::vector<TestInfo> filter(const std::vector<TestInfo>& tests, const std::string& expression) const;

    TestRunResult run(
        const std::vector<TestInfo>& tests, const std::vector<std::string>& pytestArguments = {},
        TestStartedCallback testStarted = {}, TestFinishCallback testFinished = {}
    );

    TestRunResult runInteractive(
        const std::vector<TestInfo>& tests, const std::vector<std::string>& pytestArguments = {}
    );

    int runInteractivePassthrough(
        const std::vector<TestInfo>& tests, const std::vector<std::string>& pytestArguments = {}
    );

    TestRunResult runFilter(
        const std::vector<TestInfo>& tests, const std::string& expression,
        const std::vector<std::string>& pytestArguments = {},
        TestStartedCallback testStarted = {}, TestFinishCallback testFinished = {}
    );

private:
    std::string root;
    std::unique_ptr<PytestProcess> process;
};
}

#endif // PYTEST_RUNNER_H
