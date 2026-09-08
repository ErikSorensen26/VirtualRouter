// PytestSelection.cpp

#include "PytestSelection.h"

namespace test::pytest
{
PytestSelection::PytestSelection(PytestTree& tree)
    : tree(tree)
{}

void PytestSelection::initialize()
{
    rebuildList();
}

namespace
{
void appendNode(PytestNode& node, int depth, std::vector<Entry>& out)
{
    Entry groupEntry {};
    groupEntry.type = Entry::GROUP;
    groupEntry.node = &node;
    groupEntry.depth = depth;

    out.push_back(groupEntry);

    if (!node.open)
        return;

    for (const TestInfo& test : node.items)
    {
        Entry testEntry {};
        testEntry.type = Entry::TEST;
        testEntry.node = &node;
        testEntry.depth = depth + 1;
        testEntry.test = test;

        out.push_back(testEntry);
    }

    for (PytestNode& child : node.children)
        appendNode(child, depth + 1, out);
}
}

void PytestSelection::rebuildList()
{
    flatEntries.clear();

    appendNode(tree.root(), 0, flatEntries);

    if (flatEntries.empty())
        cursorIndex = 0;
    else if (cursorIndex >= static_cast<int>(flatEntries.size()))
        cursorIndex = static_cast<int>(flatEntries.size()) - 1;
}

const std::vector<Entry>& PytestSelection::flatList() const
{
    return flatEntries;
}

int PytestSelection::cursor() const
{
    return cursorIndex;
}

int PytestSelection::rangeStart() const
{
    return rangeStartIndex;
}

bool PytestSelection::isInRange(int index) const
{
    if (rangeStartIndex < 0)
        return false;

    return (index >= rangeStartIndex && index <= cursorIndex) ||
        (index >= cursorIndex && index <= rangeStartIndex);
}

void PytestSelection::setCursor(int index)
{
    if (flatEntries.empty())
    {
        cursorIndex = 0;
        return;
    }

    if (index < 0) index = 0;
    if (index >= static_cast<int>(flatEntries.size()))
        index = static_cast<int>(flatEntries.size()) - 1;

    cursorIndex = index;
}

void PytestSelection::toggleCurrentOpen(bool open)
{
    if (flatEntries.empty())
        return;

    const Entry& entry = flatEntries[cursorIndex];

    if (entry.type != Entry::GROUP)
        return;

    entry.node->open = open;
    rebuildList();
}

namespace
{
void collectUnder(const PytestNode& node, std::vector<TestInfo>& out)
{
    out.insert(out.end(), node.items.begin(), node.items.end());

    for (const PytestNode& child : node.children)
        collectUnder(child, out);
}
}

std::vector<TestInfo> PytestSelection::currentSelection() const
{
    if (flatEntries.empty())
        return {};

    const Entry& entry = flatEntries[cursorIndex];

    if (entry.type == Entry::TEST)
        return {entry.test};

    std::vector<TestInfo> result;
    collectUnder(*entry.node, result);
    return result;
}

std::vector<TestInfo> PytestSelection::takeRangeSelection()
{
    if (rangeStartIndex < 0 || flatEntries.empty())
        return {};

    int first = rangeStartIndex;
    int second = cursorIndex;

    if (first > second)
        std::swap(first, second);

    std::vector<TestInfo> result;

    for (int i = first; i <= second; ++i)
    {
        if (flatEntries[i].type == Entry::TEST)
            result.push_back(flatEntries[i].test);
    }

    rangeStartIndex = -1;
    return result;
}

void PytestSelection::markRange()
{
    if (flatEntries.empty())
        return;

    rangeStartIndex = cursorIndex;
}
}
