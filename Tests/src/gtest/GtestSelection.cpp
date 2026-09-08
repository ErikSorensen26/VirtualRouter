// GtestSelection.cpp

#include "GtestSelection.h"
#include "GtestFilter.h"

namespace test::gtest
{
namespace
{
GtestNode* findSuiteNode(GtestNode& node, const std::string& suiteName)
{
    for (GtestNode& child : node.children)
    {
        if (child.isLeaf() && child.label == suiteName)
            return &child;

        if (GtestNode* found = findSuiteNode(child, suiteName))
            return found;
    }

    return nullptr;
}

void appendNode(GtestNode& node, int depth, std::vector<Entry>& out)
{
    Entry entry {};
    entry.type = Entry::GROUP;
    entry.node = &node;
    entry.depth = depth;

    out.push_back(entry);

    if (!node.open)
        return;

    for (const std::string& test : node.items)
    {
        Entry testEntry {};
        testEntry.type = Entry::TEST;
        testEntry.node = &node;
        testEntry.depth = depth + 1;
        testEntry.test = test;

        out.push_back(testEntry);
    }

    for (GtestNode& child : node.children)
        appendNode(child, depth + 1, out);
}
}

GtestSelection::GtestSelection(
    GtestRegistry& registry,
    DefaultSuiteState& defaultSuiteState,
    GtestModeState& modeState
)
    : registry(registry), defaultSuiteState(defaultSuiteState), modeState(modeState)
{}

void GtestSelection::initialize()
{
    std::string savedScope;

    if (modeState.load(savedScope, disabledTests))
    {
        scope = savedScope;

        if (scope.size() >= 2 && scope.compare(scope.size() - 2, 2, ".*") == 0)
        {
            suite = scope.substr(0, scope.size() - 2);

            GtestNode* found = findSuiteNode(registry.root(), suite);

            if (found)
            {
                inTestMode = true;
                scopedSuite = found;
                scopedSuite->open = true;
            }
            else
            {
                inTestMode = false;
                scope.clear();
                suite.clear();
                disabledTests.clear();
                modeState.clear();
            }
        }
    }

    rebuildList();
}

void GtestSelection::rebuildList()
{
    flatEntries.clear();

    if (inTestMode && scopedSuite)
    {
        appendNode(*scopedSuite, 0, flatEntries);
    }
    else
    {
        for (GtestNode& group : registry.root().children)
            appendNode(group, 0, flatEntries);
    }

    if (flatEntries.empty())
        cursorIndex = 0;
    else if (cursorIndex >= static_cast<int>(flatEntries.size()))
        cursorIndex = static_cast<int>(flatEntries.size()) - 1;
}

const std::vector<Entry>& GtestSelection::flatList() const
{
    return flatEntries;
}

bool GtestSelection::testMode() const
{
    return inTestMode;
}

const std::string& GtestSelection::modeScope() const
{
    return scope;
}

int GtestSelection::cursor() const
{
    return cursorIndex;
}

int GtestSelection::rangeStart() const
{
    return rangeStartIndex;
}

bool GtestSelection::isDisabled(const std::string& suiteName, const std::string& test) const
{
    return disabledTests.find(suiteName + "." + test) != disabledTests.end();
}

bool GtestSelection::isInRange(int index) const
{
    if (rangeStartIndex < 0)
        return false;

    return (index >= rangeStartIndex && index <= cursorIndex) ||
        (index >= cursorIndex && index <= rangeStartIndex);
}

void GtestSelection::setCursor(int index)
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

void GtestSelection::toggleCurrentOpen(bool open)
{
    if (flatEntries.empty())
        return;

    const Entry& entry = flatEntries[cursorIndex];

    if (entry.type != Entry::GROUP)
        return;

    entry.node->open = open;
    rebuildList();
}

std::string GtestSelection::currentFilter() const
{
    if (flatEntries.empty())
        return NOTHING_TO_RUN;

    return GtestFilter::forEntry(flatEntries[cursorIndex]);
}

void GtestSelection::runCurrent()
{
    if (flatEntries.empty())
        return;

    const std::string filter = currentFilter();

    if (filter != NOTHING_TO_RUN)
        pendingRun = filter;
}

void GtestSelection::runDefault()
{
    if (flatEntries.empty())
        return;

    const std::string filter = currentFilter();

    if (filter == NOTHING_TO_RUN)
        return;

    defaultSuiteState.save(filter);
    pendingRun = filter;
}

void GtestSelection::runTestMode()
{
    const std::string filter = (inTestMode && scopedSuite)
        ? GtestFilter::withDisabled(*scopedSuite, disabledTests)
        : currentFilter();

    if (filter != NOTHING_TO_RUN)
        pendingRun = filter;
}

void GtestSelection::runRange()
{
    if (!inTestMode || rangeStartIndex < 0 || flatEntries.empty())
        return;

    int first = rangeStartIndex;
    int second = cursorIndex;

    if (first > second)
        std::swap(first, second);

    std::vector<std::string> filters;

    for (int i = first; i <= second; ++i)
    {
        const Entry& entry = flatEntries[i];

        if (entry.type != Entry::TEST)
            continue;

        const std::string key = entry.node->label + "." + entry.test;

        if (disabledTests.find(key) != disabledTests.end())
            continue;

        filters.push_back(key);
    }

    rangeStartIndex = -1;

    if (filters.empty())
        return;

    std::string filter;

    for (std::size_t i = 0; i < filters.size(); ++i)
    {
        if (i != 0)
            filter += ':';

        filter += filters[i];
    }

    pendingRun = filter;
}

void GtestSelection::enterTestMode()
{
    if (flatEntries.empty())
        return;

    const Entry& entry = flatEntries[cursorIndex];

    if (entry.type != Entry::GROUP || !entry.node->isLeaf())
        return;

    inTestMode = true;
    scopedSuite = entry.node;
    suite = entry.node->label;
    scope = suite + ".*";

    disabledTests.clear();
    rangeStartIndex = -1;

    cursorIndex = 0;

    scopedSuite->open = true;
    rebuildList();

    modeState.save(scope, disabledTests);
}

void GtestSelection::exitTestMode()
{
    if (!inTestMode)
        return;

    inTestMode = false;
    scope.clear();
    suite.clear();
    scopedSuite = nullptr;
    disabledTests.clear();
    rangeStartIndex = -1;

    modeState.clear();

    rebuildList();

    cursorIndex = 0;
}

void GtestSelection::toggleDisabled()
{
    if (!inTestMode || flatEntries.empty())
        return;

    if (rangeStartIndex >= 0)
    {
        GtestFilter::toggleRangeDisabled(flatEntries, rangeStartIndex, cursorIndex, disabledTests);
        rangeStartIndex = -1;
    }
    else
    {
        const Entry& entry = flatEntries[cursorIndex];

        if (entry.type == Entry::TEST)
        {
            const std::string key = entry.node->label + "." + entry.test;

            const auto iterator = disabledTests.find(key);

            if (iterator == disabledTests.end())
                disabledTests.insert(key);
            else
                disabledTests.erase(iterator);
        }
        else if (entry.type == Entry::GROUP && entry.node->isLeaf())
        {
            for (const std::string& test : entry.node->items)
                disabledTests.insert(entry.node->label + "." + test);
        }
    }

    modeState.save(scope, disabledTests);
}

void GtestSelection::markRange()
{
    if (!inTestMode || flatEntries.empty())
        return;

    rangeStartIndex = cursorIndex;
}

bool GtestSelection::hasPendingRun() const
{
    return !pendingRun.empty();
}

std::string GtestSelection::takePendingRun()
{
    std::string result = std::move(pendingRun);
    pendingRun.clear();
    return result;
}
}
