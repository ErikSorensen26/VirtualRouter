// GtestSelection.h

#ifndef GTEST_SELECTION_H
#define GTEST_SELECTION_H

#include "DefaultSuiteState.h"
#include "Entry.hpp"
#include "GtestModeState.h"
#include "GtestRegistry.h"

#include <set>
#include <string>
#include <vector>

namespace test::gtest
{
class GtestSelection
{
public:
    GtestSelection(
        GtestRegistry& registry,
        DefaultSuiteState& defaultSuiteState,
        GtestModeState& modeState
    );

    void initialize();

    const std::vector<Entry>& flatList() const;

    bool testMode() const;
    const std::string& modeScope() const;

    int cursor() const;
    int rangeStart() const;

    void setCursor(int index);

    bool isDisabled(const std::string& suite, const std::string& test) const;
    bool isInRange(int index) const;

    void toggleCurrentOpen(bool open);

    std::string currentFilter() const;

    void runCurrent();
    void runDefault();
    void runTestMode();
    void runRange();

    void enterTestMode();
    void exitTestMode();

    void toggleDisabled();
    void markRange();

    bool hasPendingRun() const;
    std::string takePendingRun();

private:
    void rebuildList();

    GtestRegistry& registry;
    DefaultSuiteState& defaultSuiteState;
    GtestModeState& modeState;

    std::vector<Entry> flatEntries;

    bool inTestMode = false;

    std::string scope;
    std::string suite;

    GtestNode* scopedSuite = nullptr;

    std::set<std::string> disabledTests;

    int cursorIndex = 0;
    int rangeStartIndex = -1;

    std::string pendingRun;
};
}

#endif // GTEST_SELECTION_H
