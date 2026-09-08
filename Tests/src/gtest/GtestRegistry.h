// GtestRegistry.h

#ifndef GTEST_REGISTRY_H
#define GTEST_REGISTRY_H

#include "test/TreeNode.h"

#include <string>

namespace test::gtest
{
using GtestNode = test::TreeNode<std::string>;

class GtestRegistry
{
public:
    void build();

    const GtestNode& root() const;
    GtestNode& root();

private:
    GtestNode rootNode;
};
}

#endif // GTEST_REGISTRY_H
