// Entry.hpp

#ifndef ENTRY_HPP
#define ENTRY_HPP

#include "GtestRegistry.h"

#include <string>

namespace test::gtest
{
struct Entry
{
    enum Type
    {
        GROUP, // a group or suite node (node->isLeaf() tells which), rendered at its own depth
        TEST
    };

    Type type;

    GtestNode* node = nullptr;
    int depth = 0;

    std::string test; // valid only when type == TEST -- the test-case name
};
}

#endif // ENTRY_HPP
