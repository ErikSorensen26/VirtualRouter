// PytestSelection.h

#ifndef PYTEST_SELECTION_H
#define PYTEST_SELECTION_H

#include "PytestEntry.hpp"
#include "PytestTree.h"

#include <vector>

namespace test::pytest
{
class PytestSelection
{
public:
    explicit PytestSelection(PytestTree& tree);

    void initialize();

    const std::vector<Entry>& flatList() const;

    int cursor() const;
    int rangeStart() const;

    void setCursor(int index);

    bool isInRange(int index) const;

    void toggleCurrentOpen(bool open);

    std::vector<TestInfo> currentSelection() const;

    std::vector<TestInfo> takeRangeSelection();

    void markRange();

private:
    void rebuildList();

    PytestTree& tree;

    std::vector<Entry> flatEntries;

    int cursorIndex = 0;
    int rangeStartIndex = -1;
};
}

#endif // PYTEST_SELECTION_H
