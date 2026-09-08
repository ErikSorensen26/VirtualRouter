// GtestModeState.cpp

#include "GtestModeState.h"

#include <cstdio>
#include <fstream>

namespace test::gtest
{
GtestModeState::GtestModeState(const std::string& p)
    : path(p)
{}

void GtestModeState::save(const std::string& scope, const std::set<std::string>& disabledTests) const
{
    std::ofstream file(path);

    if (!file) return;

    file << scope << '\n';

    for (const std::string& test : disabledTests)
        file << test << '\n';
}

bool GtestModeState::load(std::string& scope, std::set<std::string>& disabledTests) const
{
    std::ifstream file(path);

    if (!file) return false;

    disabledTests.clear();

    if (!std::getline(file, scope))
        return false;

    std::string test;

    while (std::getline(file, test))
    {
        if (!test.empty())
            disabledTests.insert(test);
    }

    return true;
}

void GtestModeState::clear() const 
{
    std::remove(path.c_str());
}
}
