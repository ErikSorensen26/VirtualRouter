// PytestEntry.hpp

#ifndef PYTEST_ENTRY_HPP
#define PYTEST_ENTRY_HPP

#include "PytestTree.h"
#include "TestModel.hpp"

#include <string>

namespace test::pytest
{
struct Entry
{
    enum Type
    {
        GROUP, // a directory node, suite or not, rendered at its own depth
        TEST
    };

    Type type;

    PytestNode* node = nullptr;
    int depth = 0;

    TestInfo test; // valid only when type == TEST
};
}

#endif // PYTEST_ENTRY_HPP
