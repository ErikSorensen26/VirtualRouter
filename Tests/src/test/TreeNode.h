// TreeNode.h

#ifndef TREE_NODE_H
#define TREE_NODE_H

#include <string>
#include <vector>

namespace test
{
template <typename Payload>
struct TreeNode
{
    std::string label;
    bool open = false;

    std::vector<TreeNode> children;
    std::vector<Payload> items; // non-empty only on a leaf node

    bool isLeaf() const { return !items.empty(); }
};
}

#endif // TREE_NODE_H
