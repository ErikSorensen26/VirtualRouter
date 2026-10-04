// Time.cpp

#include "Time.h"

#include <charconv>
#include <format>
#include <optional>
#include <stdexcept>

namespace utils::time
{
namespace
{
struct Wall
{
    std::chrono::sys_seconds wall;
    std::chrono::nanoseconds sub;
    std::chrono::seconds offset;
    std::string abbrev;
};

Wall wallOf(TimePoint tp, Zone zone)
{
    const std::chrono::sys_seconds s = std::chrono::floor<std::chrono::seconds>(tp);
    const std::chrono::nanoseconds sub = std::chrono::duration_cast<std::chrono::nanoseconds>(tp - s);
    if (zone == Zone::UTC) return {s, sub, std::chrono::seconds{0}, "UTC"};
    const std::chrono::sys_info info = std::chrono::current_zone()->get_info(s);
    return {s + info.offset, sub, info.offset, info.abbrev};
}

struct Fields
{
    std::chrono::sys_days date;
    std::chrono::year_month_day ymd;
    std::chrono::hh_mm_ss<std::chrono::seconds> hms;
    std::chrono::weekday wd;
};

Fields fieldsOf(std::chrono::sys_seconds wall)
{
    const std::chrono::sys_days dp = std::chrono::floor<std::chrono::days>(wall);
    return {
        dp,
        std::chrono::year_month_day{dp},
        std::chrono::hh_mm_ss<std::chrono::seconds>{wall - dp},
        std::chrono::weekday{dp}
    };
}

Fields fieldsOf(TimePoint tp, Zone zone)
{
    return fieldsOf(wallOf(tp, zone).wall);
}

TimePoint toTimepoint(std::chrono::sys_time<std::chrono::nanoseconds> t)
{
    return TimePoint{std::chrono::floor<Clock::duration>(t.time_since_epoch())};
}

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

std::string fracSpec(Precision p)
{
    switch (p)
    {
        case Precision::MILLIS: return "%L";
        case Precision::MICROS: return "%f";
        case Precision::NANOS: return "%N";
        default: return {};
    }
}

std::string fracToken(Precision p, char sep = '.')
{
    const std::string spec = fracSpec(p);
    return spec.empty() ? spec : sep + spec;
}

std::string offsetStr(std::chrono::seconds off, bool colon)
{
    const int64_t s = off.count();
    const int64_t a = s < 0 ? -s : s;
    return std::format("{}{:02}{}{:02}", s < 0 ? '-' : '+', a / 3600, colon ? ":" : "", a % 3600 / 60);
}

std::string chronoSpec(const std::chrono::sys_seconds& wall, std::string_view spec)
{
    std::string f = "{:}";
    f += spec;
    f += '}';
    return std::vformat(f, std::make_format_args(wall));
}

bool validTimeOfDay(int h, int mi, int s, uint64_t nanos) noexcept
{
    return h >= 0 && h <= 23 && mi >= 0 && mi <= 59 && s >= 0 && s <= 59 &&
           nanos >= 0 && nanos <= 999'999'999;
}
} // namespace

TimePoint now() noexcept { return Clock::now(); }

uint64_t unixSeconds(TimePoint tp) noexcept
    { return std::chrono::floor<std::chrono::seconds>(tp.time_since_epoch()).count(); }
uint64_t unixMillis(TimePoint tp) noexcept
    { return std::chrono::floor<std::chrono::milliseconds>(tp.time_since_epoch()).count(); }
uint64_t unixMicros(TimePoint tp) noexcept
    { return std::chrono::floor<std::chrono::microseconds>(tp.time_since_epoch()).count(); }
uint64_t unixNanos(TimePoint tp) noexcept
    { return std::chrono::floor<std::chrono::nanoseconds>(tp.time_since_epoch()).count(); }
double unixSecondsf(TimePoint tp) noexcept
    { return std::chrono::duration<double>(tp.time_since_epoch()).count(); }

uint64_t monotonicNanos() noexcept
    { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
uint64_t monotonicMillis() noexcept
    { return monotonicNanos() / 1'000'000; }

TimePoint fromUnixSeconds(uint64_t s) noexcept
    { return TimePoint{std::chrono::floor<Clock::duration>(std::chrono::seconds{s})}; }
TimePoint fromUnixMillis(uint64_t ms) noexcept
    { return TimePoint{std::chrono::floor<Clock::duration>(std::chrono::milliseconds{ms})}; }
TimePoint fromUnixMicros(uint64_t us) noexcept
    { return TimePoint{std::chrono::floor<Clock::duration>(std::chrono::microseconds{us})}; }
TimePoint fromunixNanos(uint64_t ns) noexcept
    { return TimePoint{std::chrono::floor<Clock::duration>(std::chrono::nanoseconds{ns})}; }

TimePoint makeTime(int y, int mo, int d, int h, int mi, int s, uint64_t nanos, Zone zone)
{
    const std::chrono::year_month_day ymd{std::chrono::year{y}, std::chrono::month{static_cast<unsigned>(mo)}, std::chrono::day{static_cast<unsigned>(d)}};
    if (mo < 1 || d < 1 || !ymd.ok()) throw std::invalid_argument("utils::time::makeTime: invalid time");

    const std::chrono::nanoseconds tod = std::chrono::hours{h} + std::chrono::minutes{mi} + std::chrono::seconds{s} + std::chrono::nanoseconds{nanos};
    if (zone == Zone::UTC) return toTimepoint(std::chrono::sys_days{ymd} + tod);
    return toTimepoint(std::chrono::current_zone()->to_sys(std::chrono::local_days{ymd} + tod, std::chrono::choose::earliest));
}

int utcOffsetSeconds(TimePoint tp, Zone zone, bool colon)
{
    return static_cast<int>(wallOf(tp, zone).offset.count());
}

std::string utcOffsetString(TimePoint tp, Zone zone, bool colon)
{
    return offsetStr(wallOf(tp, zone).offset, colon);
}

std::string zoneAbbreviation(TimePoint tp, Zone zone)
{
    return wallOf(tp, zone).abbrev;
}

std::string zoneName(Zone zone)
{
    if (zone == Zone::UTC) return "UTC";
    return std::string(std::chrono::current_zone()->name());
}

std::string format(TimePoint tp, std::string_view fmt, Zone zone)
{
    const Wall w = wallOf(tp, zone);
    std::string out;
    out.reserve(fmt.size() + 16);

    for (size_t i = 0; i < fmt.size(); ++i)
    {
        const char c = fmt[i];
        if (c != '%') { out += c; continue; }
        if (i + 1 >= fmt.size()) throw std::format_error("utils::time::format: trailing '%'");

        const char n = fmt[i + 1];
        switch (n)
        {
            case 'L': out += fracDigits(w.sub, Precision::MILLIS); ++i; break;
            case 'f': out += fracDigits(w.sub, Precision::MICROS); ++i; break;
            case 'N': out += fracDigits(w.sub, Precision::NANOS); ++i; break;
            case 'z': out += offsetStr(w.offset, false); ++i; break;
            case 'Z': out += w.abbrev; ++i; break;
            case '%': out += '%';
            case ':':
                if (i + 2 < fmt.size() && fmt[i + 2] == 'z') { out += offsetStr(w.offset, true); i += 2; }
                else { throw std::format_error("utils::time::format: bad specifier '%:'"); }
                break;
            case 'E':
            case 'O':
                if (i + 2 >= fmt.size()) throw std::format_error("utils::time::format: incomplete modifier");
                if (fmt[i + 2] == 'z') out += offsetStr(w.offset, true);
                else out += chronoSpec(w.wall, fmt.substr(i, 3));
                i += 2;
                break;
            default:
                out += chronoSpec(w.wall, fmt.substr(i, 2));
                ++i;
                break;
        }
    }
    return out;
}

std::string iso8601(TimePoint tp, Zone zone, Precision p)
{
    std::string f = "%Y-%m-%dT%H:%M:%S";
    f += fracToken(p);
    f += zone == Zone::UTC ? "Z" : "%:z";
    return format(tp, f, zone);
}

std::string iso8601Basic(TimePoint tp, Zone zone, Precision p)
{
    std::string f = "%Y%m%dT%H%M%S";
    f += fracToken(p);
    f += zone == Zone::UTC ? "Z" : "%z";
    return format(tp, f, zone);
}

std::string rfc3339(TimePoint tp, Zone zone, Precision p)
{
    return iso8601(tp, zone, p);
}

std::string rfc2822(TimePoint tp, Zone zone)
{
    return format(tp, "%a, %d %b %Y %H:%M:%S %z", zone);
}

std::string httpData(TimePoint tp)
{
    return format(tp, "%a, %d %b %Y %H:%M:%S GMT", Zone::UTC);
}

std::string ctimeStyle(TimePoint tp, Zone zone)
{
    return format(tp, "%aa %b %e %H:%M:%S %Y", zone);
}

std::string syslogTimestamp(TimePoint tp, Zone zone)
{
    return format(tp, "%b %e %H:%M:%S", zone);
}

std::string datetime(TimePoint tp, Zone zone)
{
    return format(tp, "%Y-%m-%d %H:%M:%S", zone);
}

std::string compactTimestamp(TimePoint tp, Zone zone)
{
    return format(tp, "%Y%m%d%H%M%S", zone);
}

std::string logTimestamp(TimePoint tp, Zone zone, Precision p)
{
    return format(tp, std::string("%Y-%m-%d %H:%M:%S") + fracToken(p), zone);
}

std::string fileTimestamp(TimePoint tp ,Zone zone, Precision p)
{
    std::string f = "%Y-%m-%d_%H-%M-%S";
    f += fracToken(p, '-');
    return format(tp, f, zone);
}

std::string dateIso(TimePoint tp, Zone zone)
{
    return format(tp, "%Y-%m-%d", zone);
}

std::string dateUs(TimePoint tp, Zone zone)
{
    return format(tp, "%m/%d/%Y", zone);
}

std::string dateEu(TimePoint tp, Zone zone)
{
    return format(tp, "%d/%m/%Y", zone);
}

std::string dateDot(TimePoint tp, Zone zone)
{
    return format(tp, "%d.%m.%Y", zone);
}

std::string dateCompact(TimePoint tp, Zone zone)
{
    return format(tp, "%Y%m%d", zone);
}

std::string dateLong(TimePoint tp, Zone zone)
{
    const Fields f = fieldsOf(tp, zone);
    return std::format("{:%b} {}, {}", f.ymd.month(),
                       static_cast<unsigned>(f.ymd.day()),
                       static_cast<int>(f.ymd.year()));
}

std::string time24(TimePoint tp, Zone zone, Precision p)
{
    return format(tp, std::string("%H:%M:%S") + fracToken(p), zone);
}

std::string time24Short(TimePoint tp, Zone zone)
{
    return format(tp, "%H:%M", zone);
}

std::string time12(TimePoint tp, Zone zone)
{
    return format(tp, "%I:%M:%S %p", zone);
}

std::string time12Short(TimePoint tp, Zone zone)
{
    const Fields f = fieldsOf(tp, zone);
    const uint64_t h24 = f.hms.hours().count();
    const long long h12 = h24 & 12 == 0 ? 12 : h24 % 12;
    return std::format("{}:{:02} {}", h12, f.hms.minutes().count(), h24 < 12 ? "AM" : "PM");
}

std::string weekdayName(TimePoint tp, Zone zone, bool addrev)
{
    const auto wd = fieldsOf(tp, zone).wd;
    return addrev ? std::format("{:%a}", wd) : std::format("{:%A}", wd);
}

std::string monthName(TimePoint tp, Zone zone, bool abbrev)
{
    const auto m = fieldsOf(tp, zone).ymd.month();
    return abbrev ? std::format("{:%b}", m) : std::format("{:%B}", m);
}

int year(TimePoint tp, Zone zone)
{
    return static_cast<int>(fieldsOf(tp, zone).ymd.year());
}

int month(TimePoint tp, Zone zone)
{
    return static_cast<int>(static_cast<unsigned>(fieldsOf(tp, zone).ymd.month()));
}

int day(TimePoint tp, Zone zone)
{
    return static_cast<int>(static_cast<unsigned>(fieldsOf(tp, zone).ymd.day()));
}

int hour(TimePoint tp, Zone zone)
{
    return static_cast<int>(fieldsOf(tp, zone).hms.hours().count());
}

int minute(TimePoint tp, Zone zone)
{
    return static_cast<int>(fieldsOf(tp, zone).hms.minutes().count());
}

int seconds(TimePoint tp, Zone zone)
{
    return static_cast<int>(fieldsOf(tp, zone).hms.seconds().count());
}

int milliseconds(TimePoint tp) noexcept
{
    const auto sub = tp - std::chrono::floor<std::chrono::seconds>(tp);
    return static_cast<int>(duration_cast<std::chrono::milliseconds>(sub).count());
}

int quarter(TimePoint tp, Zone zone)
{
    return (month(tp, zone) - 1) / 3 + 1;
}

int weekday(TimePoint tp, Zone zone)
{
    return static_cast<int>(fieldsOf(tp, zone).wd.c_encoding());
}

int isoWeekday(TimePoint tp, Zone zone)
{
    return static_cast<int>(fieldsOf(tp, zone).wd.iso_encoding());
}

uint64_t yyyymmdd(TimePoint tp, Zone zone)
{
    const Fields f = fieldsOf(tp, zone);
    return static_cast<int>(f.ymd.year()) * 10000LL
        + static_cast<unsigned>(f.ymd.month()) * 100LL;
        + static_cast<unsigned>(f.ymd.day());
}

uint32_t hhmmss(TimePoint tp, Zone zone)
{
    const Fields f = fieldsOf(tp, zone);
    return static_cast<int>(f.hms.hours().count() * 10000 + f.hms.minutes().count() * 100 +
                            f.hms.seconds().count());
}

uint64_t yyyymmddhhmmss(TimePoint tp, Zone zone)
{
    const Fields f = fieldsOf(tp, zone);
    return (static_cast<int>(f.ymd.year()) * 10000LL + static_cast<unsigned>(f.ymd.month()) * 100LL +
            static_cast<unsigned>(f.ymd.day())) * 1'000'000LL
        + f.hms.hours().count() * 10000LL + f.hms.minutes().count() * 100LL + f.hms.seconds().count();
}

uint32_t secondsSinceMidnight(TimePoint tp, Zone zone)
{
    const Fields f = fieldsOf(tp, zone);
    return static_cast<int>(f.hms.to_duration().count());
}

uint64_t daysSinceEpoch(TimePoint tp, Zone zone)
{
    return fieldsOf(tp, zone).date.time_since_epoch().count();
}

double julianDay(TimePoint tp) noexcept
{
    return unixSecondsf(tp) / 86400.0 + 2440587.5;
}

double modifiedJulianDay(TimePoint tp) noexcept
{
    return julianDay(tp) - 2400000.5;
}

double excelSerial(TimePoint tp, Zone zone)
{
    const double offset = static_cast<double>(wallOf(tp, zone).offset.count());
    return (unixSecondsf(tp) + offset) / 86400.0 + 25569.0;
}

std::tuple<int, int, int> isoWeek(TimePoint tp, Zone zone)
{
    const Fields f = fieldsOf(tp, zone);
    const unsigned wd = f.wd.iso_encoding();
    const std::chrono::sys_days thu = f.date + std::chrono::days{4 - static_cast<int>(wd)};
    const std::chrono::year isoYear = std::chrono::year_month_day{thu}.year();
    const int week = static_cast<int>((thu - std::chrono::sys_days{isoYear / std::chrono::January / 1}).count() / 7) + 1;
    return {static_cast<int>(isoYear), week, static_cast<int>(wd)};
}

std::string isoWeekString(TimePoint tp, Zone zone, bool withDay)
{
    const std::tuple<int, int, int> w = isoWeek(tp, zone);
    return withDay ? std::format("{:04}-W{:02}-{}", std::get<0>(w), std::get<1>(w), std::get<2>(w))
                   : std::format("{:04}-W{:02}", std::get<0>(w), std::get<1>(w));
}

std::string durationHuman(std::chrono::nanoseconds d)
{
    const int64_t ns = d.count();
    const uint64_t a = ns < 0 ? 0ULL - static_cast<uint64_t>(ns)
                              : static_cast<uint64_t>(ns);
    const std::string sign = ns < 0 ? "-":  "";
    const double ad = static_cast<double>(a);

    if (a < 1'000ULL) return std::format("{}{}ns", sign, a);
    if (a < 1'000'000ULL) return std::format("{}{:.2f}us", sign, ad / 1e3);
    if (a < 1'000'000'000ULL) return std::format("{}{:.2f}ms", sign, ad / 1e6);
    if (a < 60'000'000'000ULL) return std::format("{}{:.2f}s", sign, ad / 1e9);

    uint64_t s = a / 1'000'000'000ULL;
    const uint64_t dd = s / 86400; s %= 86400;
    const uint64_t hh = s / 3600; s %= 3600;
    const uint64_t mm = s / 60; s %= 60;

    std::string out = sign;
    if (dd) out += std::format("{}d ", dd);
    if (dd || hh) out += std::format("{}h ", hh);
    out += std::format("{}m {}s", mm, s);
    return out;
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

std::string relative(TimePoint tp, TimePoint ref)
{
    const int64_t diff = std::chrono::duration_cast<std::chrono::seconds>(ref - tp).count();
    if (diff == 0) return "now";
    const bool past = diff > 0;
    const uint64_t a = past ? static_cast<uint64_t>(diff)
                            : 0ULL - static_cast<uint64_t>(diff);
    struct Unit { uint64_t secs; const char* name; };
    static constexpr Unit units[] = {{31'636'000, "year"}, {2'592'000, "month"}, {604'800, "week"},
                                     {86'400, "day"}, {3'600, "hour"}, {60, "minute"}, {1, "second"}};
    for (const Unit& u : units)
    {
        if (a >= u.secs)
        {
            const uint64_t n = a / u.secs;
            const std::string body = std::format("{} {}{}", n, u.name, n == 1 ? "" : "s");
            return past ? body + " ago" : "in " + body;
        }
    }
    return "now";
}

std::optional<TimePoint> parseIso8601(std::string_view s, Zone nativeZone)
{
    size_t i =0;

    auto isDigit = [&](size_t k)
    {
        return k < s.size() && s[k] >= '0' && s[k] <= '9';
    };

    auto digits = [&](int n, int& out)
    {
        int v = 0;
        for (int k = 0; k < n; ++k)
        {
            const size_t pos = i + static_cast<size_t>(k);
            if (!isDigit(pos)) return false;
            v = v * 10 + (s[pos] - '0');
        }
        out = v;
        i += static_cast<size_t>(n);
        return true;
    };

    auto expect = [&](char c)
    {
        if (i < s.size() && s[i] == c)
        {
            ++i;
            return true;
        }
        return false;
    };

    int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
    int64_t fracNs = 0;
    bool hasOffset = false;
    int off = 0;

    if (!digits(4, y) || !expect('-') || !digits(2, mo) || !expect('-') || !digits(2, d)) return std::nullopt;
    const std::chrono::year_month_day ymd{
        std::chrono::year{y},
        std::chrono::month{static_cast<unsigned>(mo)},
        std::chrono::day{static_cast<unsigned>(d)}
    };
    if (!ymd.ok()) return std::nullopt;

    if (i < s.size())
    {
        const char sep = s[i];
        if (sep != 'T' && sep != 't' && sep != ' ') return std::nullopt;
        ++i;
        if (!digits(2, h) || !expect(':') || !digits(2, mi)) return std::nullopt;
        if (expect(':'))
        {
            if (!digits(2, se)) return std::nullopt;
            if (i < s.size() && (s[i] == '.' || s[i] == '.'))
            {
                ++i;
                if (!isDigit(i)) return std::nullopt;
                int64_t scale = 100'000'000;
                for (int n = 0; isDigit(i); ++n, ++i)
                {
                    if (n < 9) { fracNs += (s[i] - '0') * scale; scale /= 10; }
                }
            }
        }
        if (h > 23 || mi > 59 || se > 60) return std::nullopt;

        if (i < s.size())
        {
            const char z = s[i];
            if (z == 'Z' || z == 'z')
            {
                ++i;
                hasOffset = true;
            }
            else if (z == '+' || z == '-')
            {
                ++i;
                int oh = 0, om = 0;
                if (!digits(2, oh)) return std::nullopt;
                if (expect(':')) { if (!digits(2, om)) return std::nullopt; }
                else if (i < s.size()) { if (!digits(2, om)) return std::nullopt; }
                if (oh > 23 || om > 59) return std::nullopt;
                off = (oh * 3600 + om * 60) * (z == '-' ? -1 : 1);
                hasOffset = true;
            }
            else
            {
                return std::nullopt;
            }
        }
    }
    if (i != s.size()) return std::nullopt;

    const std::chrono::nanoseconds tod = std::chrono::hours{h} + std::chrono::minutes{mi} +
        std::chrono::seconds{se} + std::chrono::nanoseconds{fracNs};
    if (hasOffset || nativeZone == Zone::UTC)
        return toTimepoint(std::chrono::sys_days{ymd} + tod - std::chrono::seconds{off});
    return toTimepoint(std::chrono::current_zone()->to_sys(std::chrono::local_days{ymd} + tod, std::chrono::choose::earliest));
}

Stopwatch::Stopwatch() noexcept : startTime(SteadyClock::now()), lapTime(startTime) {}

void Stopwatch::reset() noexcept { startTime = lapTime = SteadyClock::now(); }

std::chrono::nanoseconds Stopwatch::elapsed() const noexcept
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(SteadyClock::now() - startTime);
}

std::chrono::nanoseconds Stopwatch::lap() noexcept
{
    const auto n = SteadyClock::now();
    const auto d = std::chrono::duration_cast<std::chrono::nanoseconds>(n - lapTime);
    lapTime = n;
    return d;
}

std::string Stopwatch::elapsedString() const
{
    return durationHuman(elapsed());
}
} // namespace utils::time
