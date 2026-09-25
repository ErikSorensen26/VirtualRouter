// TestMenu.cpp

#include "TestMenu.h"

#include <algorithm>
#include <sstream>

namespace test
{
TestMenu::TestMenu(
    gtest::GtestSelection& gtestSelection, pytest::PytestSelection& pytestSelection,
    Terminal& terminal, FrameRenderer& renderer,
    TestRunner& gtestRunner, pytest::PytestTestRunner& pytestRunner
)
    : gtestSelection(gtestSelection), pytestSelection(pytestSelection),
      terminal(terminal), renderer(renderer),
      gtestRunner(gtestRunner), pytestRunner(pytestRunner)
{}

namespace
{
struct Block
{
    std::string group;
    bool isPytest;
    int begin; // inclusive index into the source flatList()
    int end;   // exclusive
};

std::vector<Block> blocksFor(const std::vector<gtest::Entry>& entries)
{
    std::vector<Block> blocks;

    for (int i = 0; i < static_cast<int>(entries.size()); ++i)
    {
        if (entries[i].type != gtest::Entry::GROUP || entries[i].depth != 0)
            continue;

        if (!blocks.empty())
            blocks.back().end = i;

        blocks.push_back(Block{entries[i].node->label, false, i, static_cast<int>(entries.size())});
    }

    return blocks;
}

std::vector<Block> blocksFor(const std::vector<pytest::Entry>& entries)
{
    std::vector<Block> blocks;

    for (int i = 0; i < static_cast<int>(entries.size()); ++i)
    {
        if (entries[i].type != pytest::Entry::GROUP || entries[i].depth != 0)
            continue;

        if (!blocks.empty())
            blocks.back().end = i;

        blocks.push_back(Block{entries[i].node->label, true, i, static_cast<int>(entries.size())});
    }

    return blocks;
}
}

void TestMenu::rebuildRows()
{
    const std::vector<gtest::Entry>& gtestEntries = gtestSelection.flatList();
    const std::vector<pytest::Entry>& pytestEntries = pytestSelection.flatList();

    std::vector<Block> blocks = blocksFor(gtestEntries);
    const std::vector<Block> pytestBlocks = blocksFor(pytestEntries);
    blocks.insert(blocks.end(), pytestBlocks.begin(), pytestBlocks.end());

    std::stable_sort(blocks.begin(), blocks.end(), [](const Block& a, const Block& b) {
        return a.group < b.group;
    });

    rows.clear();

    for (const Block& block : blocks)
    {
        for (int i = block.begin; i < block.end; ++i)
            rows.push_back(Row{block.isPytest, i});
    }

    if (rows.empty())
        cursorIndex = 0;
    else if (cursorIndex >= static_cast<int>(rows.size()))
        cursorIndex = static_cast<int>(rows.size()) - 1;
}

void TestMenu::render()
{
    const int terminalHeight = terminal.getHeight();
    const int visibleLines = terminalHeight - 4;

    std::vector<std::string> frame;

    if (pytestSelection.flatList().empty() && gtestSelection.testMode())
    {
        frame.push_back(
            "🔬 \033[1;33mTEST MODE\033[0m"
            "  —  x=disable, m=mark range, r=run, "
            "R=run range, e=exit | scope: " +
            gtestSelection.modeScope());
    }
    else
    {
        frame.push_back(
            "🔧 \033[1;34mRouter Test UI\033[0m"
            "  —  ↑↓ = move, ←/→ = collapse/expand, "
            "Enter = run, m=mark range, R=run range, "
            "t=test mode, q = quit");
    }

    frame.push_back("");

    static int scrollOffset = 0;

    if (rows.empty())
    {
        frame.push_back("No tests found.");
    }
    else
    {
        if (cursorIndex < scrollOffset)
            scrollOffset = cursorIndex;

        if (cursorIndex >= scrollOffset + visibleLines)
            scrollOffset = cursorIndex - visibleLines + 1;

        const int end = std::min(static_cast<int>(rows.size()), scrollOffset + visibleLines);

        for (int i = scrollOffset; i < end; ++i)
        {
            const Row& row = rows[i];
            std::ostringstream line;

            const bool selected = i == cursorIndex;

            if (selected)
                line << "\033[7m";

            if (row.isPytest)
            {
                const pytest::Entry& entry = pytestSelection.flatList()[row.index];
                const std::string indent(entry.depth * 2, ' ');

                if (entry.type == pytest::Entry::GROUP)
                {
                    line << indent << (entry.node->open ? "▼ " : "▶ ");
                    line << entry.node->label;
                }
                else
                {
                    const bool inRange = pytestSelection.isInRange(row.index);

                    line << indent << "• ";

                    if (inRange)
                        line << "\033[33m";

                    line << entry.test.name;

                    if (inRange)
                        line << "\033[0m";
                }
            }
            else
            {
                const gtest::Entry& entry = gtestSelection.flatList()[row.index];
                const std::string indent(entry.depth * 2, ' ');

                if (entry.type == gtest::Entry::GROUP)
                {
                    line << indent << (entry.node->open ? "▼ " : "▶ ");
                    line << entry.node->label;
                }
                else
                {
                    const bool disabled = gtestSelection.isDisabled(entry.node->label, entry.test);
                    const bool inRange = gtestSelection.isInRange(row.index);

                    line << indent << "• ";

                    if (disabled)
                        line << "\033[31m\033[9m";
                    else if (inRange)
                        line << "\033[33m";

                    line << entry.test;

                    if (disabled || inRange)
                        line << "\033[0m";
                }
            }

            if (selected)
                line << "\033[0m";

            frame.push_back(line.str());
        }
    }

    renderer.render(frame);
}

void TestMenu::runCurrent()
{
    if (rows.empty())
        return;

    const Row& row = rows[cursorIndex];

    if (row.isPytest)
    {
        pytestSelection.setCursor(row.index);
        const std::vector<pytest::TestInfo> tests = pytestSelection.currentSelection();
        if (!tests.empty())
            pytestRunner.run(tests);
    }
    else
    {
        gtestSelection.setCursor(row.index);
        gtestSelection.runCurrent();
        if (gtestSelection.hasPendingRun())
            gtestRunner.run(gtestSelection.takePendingRun());
    }
}

void TestMenu::runRange()
{
    if (rows.empty())
        return;

    const Row& row = rows[cursorIndex];

    if (row.isPytest)
    {
        pytestSelection.setCursor(row.index);
        const std::vector<pytest::TestInfo> tests = pytestSelection.takeRangeSelection();
        if (!tests.empty())
            pytestRunner.run(tests);
    }
    else
    {
        gtestSelection.setCursor(row.index);
        gtestSelection.runRange();
        if (gtestSelection.hasPendingRun())
            gtestRunner.run(gtestSelection.takePendingRun());
    }
}

void TestMenu::handleKey(char key)
{
    if (rows.empty())
        return;

    const Row& row = rows[cursorIndex];

    if (key == '\033')
    {
        const char bracket = terminal.readKey();

        if (bracket != '[')
            return;

        const char direction = terminal.readKey();

        if (direction == 'A')
        {
            if (cursorIndex > 0) --cursorIndex;
        }
        else if (direction == 'B')
        {
            if (cursorIndex + 1 < static_cast<int>(rows.size())) ++cursorIndex;
        }
        else if (direction == 'C' || direction == 'D')
        {
            const bool open = direction == 'C';

            if (row.isPytest)
            {
                pytestSelection.setCursor(row.index);
                pytestSelection.toggleCurrentOpen(open);
            }
            else
            {
                gtestSelection.setCursor(row.index);
                gtestSelection.toggleCurrentOpen(open);
            }

            rebuildRows();
        }

        return;
    }

    switch (key)
    {
    case 'j':
        if (cursorIndex + 1 < static_cast<int>(rows.size())) ++cursorIndex;
        return;
    case 'k':
        if (cursorIndex > 0) --cursorIndex;
        return;
    case 'l':
    case 'h':
        if (row.isPytest)
        {
            pytestSelection.setCursor(row.index);
            pytestSelection.toggleCurrentOpen(key == 'l');
        }
        else
        {
            gtestSelection.setCursor(row.index);
            gtestSelection.toggleCurrentOpen(key == 'l');
        }
        rebuildRows();
        return;
    case '\n':
    case '\r':
        runCurrent();
        return;
    case 'd':
        if (!row.isPytest)
        {
            gtestSelection.setCursor(row.index);
            gtestSelection.runDefault();
            if (gtestSelection.hasPendingRun())
                gtestRunner.run(gtestSelection.takePendingRun());
        }
        return;
    case 't':
        if (!row.isPytest)
        {
            gtestSelection.setCursor(row.index);
            gtestSelection.enterTestMode();
            rebuildRows();
        }
        return;
    case 'e':
        gtestSelection.exitTestMode();
        rebuildRows();
        return;
    case 'x':
        if (!row.isPytest)
        {
            gtestSelection.setCursor(row.index);
            gtestSelection.toggleDisabled();
        }
        return;
    case 'm':
        if (row.isPytest)
        {
            pytestSelection.setCursor(row.index);
            pytestSelection.markRange();
        }
        else
        {
            gtestSelection.setCursor(row.index);
            gtestSelection.markRange();
        }
        return;
    case 'r':
        if (!row.isPytest)
        {
            gtestSelection.setCursor(row.index);
            gtestSelection.runTestMode();
            if (gtestSelection.hasPendingRun())
                gtestRunner.run(gtestSelection.takePendingRun());
        }
        return;
    case 'R':
        runRange();
        return;
    default:
        return;
    }
}

int TestMenu::run()
{
    gtestSelection.initialize();
    pytestSelection.initialize();
    rebuildRows();

    terminal.clear();
    terminal.hideCursor();

    while (true)
    {
        render();

        terminal.setRawMode(true);

        const char key = terminal.readKey();

        if (key == 'q')
        {
            terminal.setRawMode(false);
            break;
        }

        handleKey(key);

        terminal.setRawMode(false);
    }

    terminal.setRawMode(false);
    terminal.showCursor();
    terminal.clear();

    return 0;
}
}
