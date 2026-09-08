// PytestProcess.h

#ifndef PYTEST_PROCESS_H
#define PYTEST_PROCESS_H

#include <string>
#include <vector>

namespace test::pytest
{
class PytestProcess
{
public:
    explicit PytestProcess(std::string pythonExecutable = "python3", std::string workingDir = ".");

    std::string execute(const std::vector<std::string>& arguments);

    int executeInteractive(const std::vector<std::string>& arguments);

private:
    std::string buildCommand(const std::vector<std::string>& arguments) const;

    std::string pythonExec;
    std::string workingDir;
};
}

#endif // PYTEST_PROCESS_H
