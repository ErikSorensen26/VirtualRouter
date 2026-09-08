// DefaultSuiteState.cpp

#include "DefaultSuiteState.h"
#include <fstream>

namespace test::gtest
{
DefaultSuiteState::DefaultSuiteState(const std::string& p)
    : path(p)
{}

bool DefaultSuiteState::load(std::string& filter) const
{
    std::ifstream file(path);
    
    if (!file) return false;

    return static_cast<bool>(std::getline(file, filter));
}

void DefaultSuiteState::save(const std::string& filter) const
{
    std::ofstream file(path);

    if (!file) return;

    file << filter << '\n';
}
}
