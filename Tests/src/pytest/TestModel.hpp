// TestModel.hpp

#ifndef TEST_MODEL_HPP
#define TEST_MODEL_HPP

#include <string>
#include <vector>

namespace test::pytest
{
enum class TestStatus
{
    PASSED,
    FAILED,
    SKIPPED,
    XPASSED,
    XFAILED,
    ERROR,
    UNKNOWN
};

struct TestInfo
{
    std::string nodeId;
    std::string name;
    std::string file;
    std::string functionName;
    std::string className;

    int line = 0;

    std::vector<std::string> keywords;
    std::vector<std::string> markers;
};

struct TestResult
{
    TestInfo test;

    TestStatus status = TestStatus::UNKNOWN;
    
    double duration = 0.0;

    std::string stdoutText;
    std::string stderrText;
    std::string failure;
};

struct TestCollection
{
    std::vector<TestInfo> tests;
};

struct TestRunResult
{
    std::vector<TestResult> tests;

    int exitCode = 0;
    bool interrupted = false;
};
}

#endif // TEST_MODEL_HPP
