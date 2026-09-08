// PytestTree.cpp

#include "PytestTree.h"

namespace test::pytest
{
namespace
{
std::vector<std::string> pathComponents(const std::string& file)
{
    std::vector<std::string> parts;
    std::size_t start = 0;

    while (true)
    {
        const std::size_t slash = file.find('/', start);
        parts.push_back(file.substr(start, slash - start));
        if (slash == std::string::npos) break;
        start = slash + 1;
    }

    return parts;
}

PytestNode& childNamed(PytestNode& parent, const std::string& label)
{
    for (PytestNode& child : parent.children)
    {
        if (child.label == label)
            return child;
    }

    parent.children.push_back(PytestNode{});
    parent.children.back().label = label;
    return parent.children.back();
}
}

void PytestTree::build(const TestCollection& collection, const std::string& rootGroup)
{
    rootNode = PytestNode{};
    rootNode.label = rootGroup;

    for (const TestInfo& info : collection.tests)
    {
        const std::vector<std::string> parts = pathComponents(info.file);

        PytestNode* node = &rootNode;

        for (std::size_t i = 0; i + 1 < parts.size(); ++i)
            node = &childNamed(*node, parts[i]);

        node->items.push_back(info);
    }
}

const PytestNode& PytestTree::root() const
{
    return rootNode;
}

PytestNode& PytestTree::root()
{
    return rootNode;
}
}
