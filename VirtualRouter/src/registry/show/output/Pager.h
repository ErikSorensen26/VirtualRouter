/**
 * @file Pager.h
 * @brief A show produced a page at a time.
 * @ingroup SHOW
 */

#ifndef SHOW_PAGER_H
#define SHOW_PAGER_H

#include "utils/Callback.hpp"
#include <memory>

#include "registry/show/format/Legend.h"
#include "registry/show/format/LineBuilder.h"
#include "registry/show/format/Output.h"
#include "registry/show/format/Table.h"

namespace show
{
/**
 * @brief Runs a render and hands its lines out a page at a time, stopping the render between pages.
 *
 * The render runs on a stack of its own, in the thread that asks for the pages: no thread is started. It runs only as far
 * as a page needs, so memory is a page plus whatever the render keeps, and the first page is ready as soon as its lines are
 * final. A table that streams (see Interpreter::setStreaming()) writes its rows as the pages ask for them.
 *
 * Whatever the render reads (the context, the stat behind it) must stay the same, and stay alive, between pages.
 */
class Pager
{
public:
    /**
     * @brief A pager over @p body; nothing runs until the first next().
     *
     * @param body    What to render: a callable given the builder to write into, run in pieces by next().
     *                It is not copied, so it must outlive the pager.
     * @param options Layout options for the builder.
     */
    template <typename F>
    explicit Pager(F& body, formatter::Options options = {})
        : Pager(Body{[](void* callable, formatter::Builder& builder) { (*static_cast<F*>(callable))(builder); },
                     std::addressof(body)}, options)
    {}

    /// @brief Stops a render that is still part-way, letting it unwind.
    ~Pager();

    Pager(const Pager&) = delete;
    Pager& operator=(const Pager&) = delete;

    /**
     * @brief The next page: up to @p maxLines more lines.
     *
     * @param[out] page Receives the lines, replacing what it held.
     * @param maxLines  The most lines to return; fewer come back only at the end of the show.
     * @return True while there may be more after this page; false once the show is over and this page is its last.
     * @throws Whatever the render threw, at the page that reached it.
     */
    bool next(formatter::Output& page, size_t maxLines);

    /// @brief Whether the show is over and every line has been handed out.
    bool finished() const noexcept;

private:
    using Body = utils::Callback<void(formatter::Builder&)>; ///< The render, bound to the caller's callable.

    Pager(Body body, formatter::Options options);

    struct Impl;
    std::unique_ptr<Impl> impl;
};
}

#endif // SHOW_PAGER_H
