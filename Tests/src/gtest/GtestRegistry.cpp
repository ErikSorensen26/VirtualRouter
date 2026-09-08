// GtestRegistry.cpp

#include "GtestRegistry.h"
#include "GeneratedSuiteMap.h"
#include <gtest/gtest.h>

namespace test::gtest
{
namespace
{
GtestNode& childNamed(GtestNode& parent, const std::string& label)
{
    for (GtestNode& child : parent.children)
    {
        if (child.label == label)
            return child;
    }

    parent.children.push_back(GtestNode{});
    parent.children.back().label = label;
    return parent.children.back();
}
}

void GtestRegistry::build()
{
    rootNode = GtestNode{};

    const std::map<std::string, std::string>& suiteToDir = getSuiteGeneratedMap();

    ::testing::UnitTest* unitTest = ::testing::UnitTest::GetInstance();

    for (int suiteIndex = 0; suiteIndex < unitTest->total_test_suite_count(); ++suiteIndex)
    {
        const ::testing::TestSuite* suite = unitTest->GetTestSuite(suiteIndex);

        const std::string suiteName = suite->name();

        const auto dirIterator = suiteToDir.find(suiteName);

        if (dirIterator == suiteToDir.end())
            continue;

        GtestNode& groupNode = childNamed(rootNode, dirIterator->second);
        GtestNode& suiteNode = childNamed(groupNode, suiteName);

        for (int testIndex = 0; testIndex < suite->total_test_count(); ++testIndex)
        {
            const ::testing::TestInfo* test = suite->GetTestInfo(testIndex);
            suiteNode.items.push_back(test->name());
        }
    }
}

const GtestNode& GtestRegistry::root() const
{
    return rootNode;
}

GtestNode& GtestRegistry::root()
{
    return rootNode;
}
}
