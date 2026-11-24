/**
 * @file PagePrinter.h
 * @brief Prints a show's pages to the terminal through the line's output filter.
 * @ingroup SHOW
 */

#ifndef SHOW_PAGE_PRINTER_H
#define SHOW_PAGE_PRINTER_H

#include <optional>
#include <regex>
#include <string>
#include <vector>

#include "cli/session/OutputFilter.h"
#include "cli/terminal/ConsoleController.hpp"
#include "cli/terminal/Style.hpp"
#include "registry/show/format/Output.h"

namespace show
{
/// @brief Decides, line by line, what a `| include|exclude|begin <regex>` filter lets through.
class LineFilter
{
public:
    explicit LineFilter(const cli::OutputFilter& filter);

    bool active() const { return filter.mode != cli::OutputFilter::Mode::NONE; }

    /// @brief True when @p line is kept; lines must be offered in order, since `begin` keeps from its first match on.
    bool keep(const std::string& line);

private:
    /// @brief Whether the pattern is found in @p line, as a regex when it is one and as plain text when not.
    bool matches(const std::string& line);

    const cli::OutputFilter& filter;
    std::optional<std::regex> re;
    bool started = false;
};

/**
 * @brief Prints pages, keeping what the filter does; a run of one style goes out as one print, however many pages it spans.
 *
 * One print per run is what the terminal pays for per call. The output starts on a new line.
 */
class PagePrinter
{
public:
    PagePrinter(cli::ConsoleController& controller, const cli::OutputFilter& filter)
        : controller(controller), filter(filter) {}

    /// @brief Prints @p page, holding back its last run of one style in case the next page carries it on.
    void print(const formatter::Output& page);

    /// @brief Prints what is still held back.
    void finish();

private:
    /// @brief The segments of the lines the filter keeps.
    std::vector<const formatter::Segment*> filtered(const std::vector<formatter::Segment>& segments);

    /// @brief Adds @p segment to the run being held, printing that run first when the style changes.
    void write(const formatter::Segment& segment);

    cli::ConsoleController& controller;
    LineFilter filter;
    std::string pending = "\r\n";
    cli::Style pendingStyle;
};
}

#endif // SHOW_PAGE_PRINTER_H
