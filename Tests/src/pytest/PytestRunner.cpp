// PytestRunner.cpp

#include "PytestRunner.h"
#include "PytestProcess.h"

#include <utils/Json.hpp>
#include <stdexcept>
#include <utility>
#include <ranges>
#include <fstream>
#include <sstream>

#include <cstdio>
#include <unistd.h>

namespace test::pytest
{
namespace
{
TestInfo parseTestInfo(const utils::json::JsonNode& value)
{
    TestInfo test;

    test.nodeId = value["node_id"].asString();
    test.name = value["name"].asString();
    test.file = value["file"].asString();
    test.functionName = value["function_name"].asString();

    const utils::json::JsonNode* node = nullptr;
    node = value.find("class_name");
    test.className = (node && !node->isNull()) ? node->asString() : "";
    node = value.find("line");
    test.line = node ? node->asNumber() : 0;

    if (auto* keys = value.find("keywords"); keys && keys->isArray())
    {
        test.keywords.reserve(keys->size());
        std::transform(
            keys->begin(), keys->end(), std::back_inserter(test.keywords),
            [](const utils::json::JsonNode& node){ return std::string(node.asString()); }
        );
    }

    if (auto* marks = value.find("markers"); marks && marks->isArray())
    {
        test.markers.reserve(marks->size());
        std::transform(
            marks->begin(), marks->end(), std::back_inserter(test.markers),
            [](const utils::json::JsonNode& node) { return std::string(node.asString()); }
        );
    }

    return test;    
}

TestStatus parseStatus(std::string_view status)
{
    if (status == "passed")
        return TestStatus::PASSED;
    else if (status == "failed")
        return TestStatus::FAILED;
    else if (status == "skipped")
        return TestStatus::SKIPPED;
    else if (status == "xfailed")
        return TestStatus::XFAILED;
    else if (status == "xpassed")
        return TestStatus::XPASSED;
    else if (status == "error")
        return TestStatus::ERROR;
    return TestStatus::UNKNOWN;
}

TestResult parseTestResult(const utils::json::JsonNode& value)
{
    TestResult result;

    result.test = parseTestInfo(value["test"]);
    result.status = parseStatus(value["status"].asString());
    result.duration = value["duration"].asNumber();
    result.stdoutText = value["stdout"].asString();
    result.stderrText = value["stderr"].asString();

    auto* node = value.find("longrepr");
    result.failure = node ? node->asString() : "";

    return result;
}
}

PytestRunner::PytestRunner(std::string root, std::string pytonExec, std::string backendDir)
    : root(std::move(root)),
      process(std::make_unique<PytestProcess>(std::move(pytonExec), std::move(backendDir)))
{}

TestCollection PytestRunner::collect(const std::vector<std::string>& pytestArguments)
{
    std::vector<std::string> arguments;

    arguments.push_back("collect");
    arguments.push_back("--root");
    arguments.push_back(root);

    for (const std::string& argument : pytestArguments)
        arguments.push_back(argument);

    const std::string output = process->execute(arguments);

    utils::json::JsonParser parser(output);
    utils::json::JsonNode response = parser.parseDocument();

    if (response["event"].asString() != "collection")
        throw std::runtime_error("pytest backend returned unexpected collect event");

    TestCollection collection;

    for (const auto& value : response["tests"])
    {
        collection.tests.push_back(parseTestInfo(value));
    }

    return collection;
}

std::vector<TestInfo> PytestRunner::filter(const std::vector<TestInfo>& tests, const std::string& expression) const
{
    if (expression.empty())
        return tests;

    std::vector<TestInfo> result;

    for (const TestInfo& test : tests)
    {
        bool matched = false;

        if (test.nodeId.find(expression) != std::string::npos)
            matched = true;
        if (test.name.find(expression) != std::string::npos)
            matched = true;
        if (test.file.find(expression) != std::string::npos)
            matched = true;
        if (test.className.find(expression) != std::string::npos)
            matched = true;
        if (matched)
            result.push_back(test);
    }

    return result;
}

namespace
{
TestRunResult parseRunResponse(
    const utils::json::JsonNode& response,
    PytestRunner::TestStartedCallback testStarted, PytestRunner::TestFinishCallback testFinished
)
{
    if (response["event"].asString() != "run")
        throw std::runtime_error("pytest backend returned unexpected run event");

    TestRunResult result;

    const utils::json::JsonNode* node = nullptr;
    node = response.find("exit_code");
    result.exitCode = node ? node->asNumber() : 1;
    node = response.find("interrupted");
    result.interrupted = node ? node->asBool() : false;

    for (const auto& value : response["tests"])
    {
        TestResult testResult = parseTestResult(value);

        if (testStarted) testStarted(testResult.test);
        if (testFinished) testFinished(testResult);

        result.tests.push_back(std::move(testResult));
    }

    return result;
}
}

TestRunResult PytestRunner::run(
    const std::vector<TestInfo>& tests, const std::vector<std::string>& pytestArguments,
    TestStartedCallback testStarted, TestFinishCallback testFinished
)
{
    std::vector<std::string> arguments;

    arguments.push_back("run");
    arguments.push_back("--root");
    arguments.push_back(root);

    for (const std::string& argument : pytestArguments)
        arguments.push_back(argument);

    for (const TestInfo& test : tests)
    {
        arguments.push_back("--test");
        arguments.push_back(test.nodeId);
    }

    const std::string output = process->execute(arguments);

    utils::json::JsonParser parser(output);
    const utils::json::JsonNode response = parser.parseDocument();

    return parseRunResponse(response, std::move(testStarted), std::move(testFinished));
}

TestRunResult PytestRunner::runInteractive(
    const std::vector<TestInfo>& tests, const std::vector<std::string>& pytestArguments
)
{
    char resultPathTemplate[] = "/tmp/pytest_result_XXXXXX";

    const int fd = mkstemp(resultPathTemplate);

    if (fd == -1)
        throw std::runtime_error("failed to create a temp file for the pytest result");

    close(fd);

    const std::string resultPath = resultPathTemplate;

    std::vector<std::string> arguments;

    arguments.push_back("run-interactive");
    arguments.push_back("--root");
    arguments.push_back(root);
    arguments.push_back("--result-file");
    arguments.push_back(resultPath);

    for (const std::string& argument : pytestArguments)
        arguments.push_back(argument);

    for (const TestInfo& test : tests)
    {
        arguments.push_back("--test");
        arguments.push_back(test.nodeId);
    }

    process->executeInteractive(arguments);

    std::ifstream resultFile(resultPath);

    if (!resultFile)
    {
        std::remove(resultPath.c_str());
        throw std::runtime_error("pytest backend produced no result file");
    }

    std::ostringstream contents;
    contents << resultFile.rdbuf();
    resultFile.close();
    std::remove(resultPath.c_str());

    utils::json::JsonParser parser(contents.str());
    const utils::json::JsonNode response = parser.parseDocument();

    return parseRunResponse(response, {}, {});
}

int PytestRunner::runInteractivePassthrough(
    const std::vector<TestInfo>& tests, const std::vector<std::string>& pytestArguments
)
{
    std::vector<std::string> arguments;

    arguments.push_back("run-passthrough");
    arguments.push_back("--root");
    arguments.push_back(root);

    for (const std::string& argument : pytestArguments)
        arguments.push_back(argument);

    for (const TestInfo& test : tests)
    {
        arguments.push_back("--test");
        arguments.push_back(test.nodeId);
    }

    return process->executeInteractive(arguments);
}

TestRunResult PytestRunner::runFilter(
    const std::vector<TestInfo>& tests, const std::string& expression,
    const std::vector<std::string>& pytestArguments,
    TestStartedCallback testStarted, TestFinishCallback testFinished
)
{
    const std::vector<TestInfo> selected = filter(tests, expression);
    return run(selected, pytestArguments, std::move(testStarted), std::move(testFinished));
}
}
