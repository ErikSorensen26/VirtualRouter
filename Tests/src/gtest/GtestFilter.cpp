// GtestFilter.cpp

#include "GtestFilter.h"
#include <sstream>
#include <vector>

namespace test::gtest
{
namespace
{
void collectSuiteFilters(const GtestNode& node, std::vector<std::string>& out)
{
    if (node.isLeaf())
    {
        out.push_back(node.label + ".*");
        return;
    }

    for (const GtestNode& child : node.children)
        collectSuiteFilters(child, out);
}
}

std::string GtestFilter::forEntry(const Entry& entry)
{
    if (entry.type == Entry::TEST)
        return entry.node->label + ".*";

    std::vector<std::string> filters;
    collectSuiteFilters(*entry.node, filters);

    if (filters.empty())
        return NOTHING_TO_RUN;

    std::ostringstream result;

    for (size_t i = 0; i < filters.size(); ++i)
    {
        if (i != 0)
            result << ':';

        result << filters[i];
    }

    return result.str();
}

void GtestFilter::toggleRangeDisabled(
    const std::vector<Entry>& flatList,
    int first, int second,
    std::set<std::string>& disabledTests
)
{
    if (first > second)
        std::swap(first, second);

    for (int i = first; i <= second; ++i)
    {
        if (flatList[i].type != Entry::TEST)
            continue;

        const std::string key = flatList[i].node->label + "." + flatList[i].test;

        const auto iterator = disabledTests.find(key);

        if (iterator == disabledTests.end())
            disabledTests.insert(key);
        else
            disabledTests.erase(iterator);
    }
}

std::string GtestFilter::withDisabled(
    const GtestNode& suiteNode,
    const std::set<std::string>& disabledTests
)
{
    std::vector<std::string> enabledTests;

    for (const std::string& test : suiteNode.items)
    {
        const std::string key = suiteNode.label + "." + test;

        if (disabledTests.find(key) == disabledTests.end())
            enabledTests.push_back(key);
    }

    if (enabledTests.empty())
        return NOTHING_TO_RUN;

    std::ostringstream result;

    for (size_t i = 0; i < enabledTests.size(); ++i)
    {
        if (i != 0)
            result << ':';

        result << enabledTests[i];
    }

    return result.str();
}
}
