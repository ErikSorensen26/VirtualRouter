// PythonProcess.cpp

#include "PytestProcess.h"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <sys/wait.h>

namespace test::pytest
{
PytestProcess::PytestProcess(std::string pyExec, std::string workDir)
    : pythonExec(std::move(pyExec)), workingDir(std::move(workDir))
{}

std::string PytestProcess::buildCommand(const std::vector<std::string>& arguments) const
{
    std::string command;

    command += "cd \"";
    for (char character : workingDir)
    {
        if (character == '"' || character == '\\')
            command += '\\';
        command += character;
    }
    command += "\" && ";

    command += pythonExec;
    command += " -m pytest_backend";

    for (const std::string& argument : arguments)
    {
        command += " \"";

        for (char character : argument)
        {
            if (character == '"' || character == '\\')
                command += '\\';

            command += character;
        }
        command += '"';
    }

    return command;
}

std::string PytestProcess::execute(const std::vector<std::string>& arguments)
{
    const std::string command = buildCommand(arguments) + " 2>&1";

    FILE* pipe = popen(command.c_str(), "r");

    if (!pipe)
        throw std::runtime_error("failed to start pytest backend");

    std::string output;

    char buffer[4096];

    while (true)
    {
        const std::size_t count = fread(buffer, 1, sizeof(buffer), pipe);
        if (count == 0)
            break;
        output.append(buffer, count);
    }

    const int status = pclose(pipe);

    if (status == -1)
        throw std::runtime_error("failed to wait for pytest backend");
    if (output.empty())
        throw std::runtime_error("pytest backend produced no output");
    return output;
}

int PytestProcess::executeInteractive(const std::vector<std::string>& arguments)
{
    const std::string command = buildCommand(arguments);

    const int status = std::system(command.c_str());

    if (status == -1)
        throw std::runtime_error("failed to start pytest backend");

    if (WIFEXITED(status))
        return WEXITSTATUS(status);

    return -1;
}
}
