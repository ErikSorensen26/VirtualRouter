// GtestFilter.h

#ifndef GTEST_FILTER_H
#define GTEST_FILTER_H

#include "Entry.hpp"
#include "GtestRegistry.h"

#include <set>
#include <string>

#define NOTHING_TO_RUN "NOTHING_TO_RUN"

namespace test::gtest
{
class GtestFilter
{
public:
    static std::string forEntry(const Entry& entry);

    static void toggleRangeDisabled(
        const std::vector<Entry>& flatList,
        int first, int second,
        std::set<std::string>& disabledTests
    );

    // suiteNode's own test-case items, minus whatever's in disabledTests.
    static std::string withDisabled(
        const GtestNode& suiteNode,
        const std::set<std::string>& disabledTests
    );
};
}

#endif // GTEST_FILTER_H
