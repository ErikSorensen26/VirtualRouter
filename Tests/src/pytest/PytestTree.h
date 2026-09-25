// PytestTree.h

#ifndef PYTEST_TREE_H
#define PYTEST_TREE_H

#include "TestModel.hpp"
#include "test/TreeNode.h"

namespace test::pytest
{
using PytestNode = test::TreeNode<TestInfo>;

class PytestTree
{
public:
    void build(const TestCollection& collection, const std::string& rootGroup);

    const PytestNode& root() const;
    PytestNode& root();

private:
    PytestNode rootNode;
};
}

#endif // PYTEST_TREE_H
