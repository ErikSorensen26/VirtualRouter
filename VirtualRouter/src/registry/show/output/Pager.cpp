#include "registry/show/output/Pager.h"

#include <algorithm>
#include <exception>
#include <utility>

#include "registry/show/output/Fiber.h"

namespace show
{
namespace
{
// Thrown inside the render to stop it when its pager goes away part-way.
struct Cancelled
{
};
}

struct Pager::Impl final : formatter::LineSink
{
    Impl(Body b, formatter::Options options) : body(std::move(b)), builder(options) { builder.setSink(this, 1); }

    // Lines the builder has finished: kept for the page, and the render stops once the page is full.
    void take(const formatter::Output& finished, size_t count) override
    {
        pending.append(finished, 0, count);
        if (pending.records.size() < wanted) return;
        fiber.yield();
        if (cancelled) throw Cancelled{};
    }

    void render()
    {
        try
        {
            body(builder);
            builder.finish();
        }
        catch (const Cancelled&)
        {
        }
    }

    Body body;
    formatter::Builder builder;
    formatter::Output pending;          // Lines the builder finished that no page has taken yet.
    size_t wanted = 0;                  // The page size being filled.
    bool cancelled = false;
    Fiber fiber{[this] { render(); }};  // The stack the render runs on.
};

Pager::Pager(Body body, formatter::Options options) : impl(std::make_unique<Impl>(std::move(body), options)) {}

Pager::~Pager()
{
    if (impl && impl->fiber.started() && !impl->fiber.finished())
    {
        impl->cancelled = true;
        impl->fiber.resume();      // the render unwinds, and ends
    }
}

bool Pager::next(formatter::Output& page, size_t maxLines)
{
    page.clear();
    Impl& i = *impl;
    if (maxLines == 0) return !finished();
    i.wanted = maxLines;
    while (i.pending.records.size() < maxLines && !i.fiber.finished())
    {
        i.fiber.resume();
        if (std::exception_ptr error = i.fiber.takeError()) std::rethrow_exception(error);
    }

    // What is handed out is forgotten, so what is kept is only what no page has asked for yet.
    const size_t taken = std::min(maxLines, i.pending.records.size());
    page.append(i.pending, 0, taken);
    i.pending.dropFront(taken);
    return !i.pending.records.empty() || !i.fiber.finished();
}

bool Pager::finished() const noexcept
{
    return impl->fiber.finished() && impl->pending.records.empty();
}
}
