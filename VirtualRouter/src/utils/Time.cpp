// Time.cpp

#include "utils/Time.h"

#include <charconv>
#include <cstdint>

namespace utils::time
{
namespace
{
// Kept off std::format: these run on every show-command duration and std::format drags ~80 KB into the binary
void appendPadded(std::string& out, uint64_t value, size_t width)
{
    char buf[24];
    const auto end = std::to_chars(buf, buf + sizeof buf, value).ptr;
    const size_t len = static_cast<size_t>(end - buf);
    if (len < width) out.append(width - len, '0');
    out.append(buf, len);
}

std::string fracDigits(std::chrono::nanoseconds sub, Precision p)
{
    const uint64_t ns = static_cast<uint64_t>(sub.count());
    std::string out;
    switch (p)
    {
        case Precision::MILLIS: appendPadded(out, ns / 1'000'000, 3); break;
        case Precision::MICROS: appendPadded(out, ns / 1'000, 6); break;
        case Precision::NANOS: appendPadded(out, ns, 9); break;
        default: break;
    }
    return out;
}
}

std::string durationClock(std::chrono::nanoseconds d, Precision p)
{
    const int64_t ns = d.count();
    const uint64_t a = ns < 0 ? 0ULL - static_cast<uint64_t>(ns)
                              : static_cast<uint64_t>(ns);
    const uint64_t total = a / 1'000'000'000ULL;
    std::string out = ns < 0 ? "-" : "";
    appendPadded(out, total / 3600, 2);
    out += ':';
    appendPadded(out, total % 3600 / 60, 2);
    out += ':';
    appendPadded(out, total % 60, 2);
    if (p != Precision::SECONDS)
        out += "." + fracDigits(std::chrono::nanoseconds{static_cast<int64_t>(a % 1'000'000'000ULL)}, p);
    return out;
}

std::string durationUptime(std::chrono::seconds d)
{
    const int64_t raw = d.count();
    const uint64_t s = raw < 0 ? 0ULL : static_cast<uint64_t>(raw);

    constexpr uint64_t minute = 60, hour = 3600, day = 86400, week = 7 * day, year = 365 * day;

    std::string out;
    if (s < day)
    {
        appendPadded(out, s / hour, 2);
        out += ':';
        appendPadded(out, s % hour / minute, 2);
        out += ':';
        appendPadded(out, s % minute, 2);
    }
    else if (s < week)
    {
        appendPadded(out, s / day, 0);
        out += 'd';
        appendPadded(out, s % day / hour, 2);
        out += 'h';
    }
    else if (s < year)
    {
        appendPadded(out, s / week, 0);
        out += 'w';
        appendPadded(out, s % week / day, 0);
        out += 'd';
    }
    else
    {
        appendPadded(out, s / year, 0);
        out += 'y';
        appendPadded(out, s % year / week, 0);
        out += 'w';
    }
    return out;
}

std::string durationWords(std::chrono::seconds d, bool sparse)
{
    const int64_t raw = d.count();
    const std::string sign = raw < 0 ? "-" : "";
    uint64_t rem = raw < 0 ? 0ULL - static_cast<uint64_t>(raw) : static_cast<uint64_t>(raw);

    struct Unit { uint64_t secs; const char* name; };
    static constexpr Unit units[] = {{365 * 86400, "year"}, {7 * 86400, "week"},
                                     {86400, "day"}, {3600, "hour"}, {60, "minute"}};

    std::string out = sign;
    bool started = false, wrote = false;
    for (const Unit& u : units)
    {
        const uint64_t n = rem / u.secs;
        rem %= u.secs;

        if (n) started = true;
        // Leading zero units never print; interior ones only when not sparse.
        if (!started || (n == 0 && sparse)) continue;

        if (wrote) out += ", ";
        appendPadded(out, n, 0);
        out += ' ';
        out += u.name;
        if (n != 1) out += 's';
        wrote = true;
    }
    if (!wrote) out += "0 minutes";
    return out;
}
}
