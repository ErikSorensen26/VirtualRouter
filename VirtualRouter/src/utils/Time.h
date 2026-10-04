/**
 * TODO add doxy comment
 */

#ifndef UTILS_TIME_H
#define UTILS_TIME_H

#include <chrono>
#include <optional>
#include <string_view>

namespace utils::time
{
using Clock = std::chrono::system_clock;
using TimePoint = Clock::time_point;

enum class Zone { UTC, LOCAL };
enum class Precision { SECONDS, MILLIS, MICROS, NANOS };

inline constexpr Zone kDefaultZone = Zone::LOCAL;

// CALENDAR HELPERS

constexpr bool isLeapYear(int y) noexcept { return std::chrono::year{y}.is_leap(); }
constexpr int daysInYear(int y) noexcept { return isLeapYear(y) ? 366 : 365; }
constexpr int daysInMonth(int y, int m) noexcept
{
    return static_cast<int>(static_cast<unsigned>(
        (std::chrono::year{y} /  std::chrono::month{static_cast<unsigned>(m)} / std::chrono::last).day()));
}

// CURRENT TIME & NUMERIC EPOCH

TimePoint now() noexcept;

uint64_t unixSeconds(TimePoint tp = now()) noexcept;
uint64_t unixMillis(TimePoint tp = now()) noexcept;
uint64_t unixMicros(TimePoint tp = now()) noexcept;
uint64_t unixNanos(TimePoint tp = now()) noexcept;
double unixSecondsf(TimePoint tp = now()) noexcept;

// MONOTONIC CLOCK

uint64_t monotonicNanos() noexcept;
uint64_t monotonicMillis() noexcept;

TimePoint fromUnixSeconds(uint64_t s) noexcept;
TimePoint fromUnixMillis(uint64_t s) noexcept;
TimePoint fromUnixMicros(uint64_t s) noexcept;
TimePoint fromunixNanos(uint64_t s) noexcept;

TimePoint makeTime(int y, int mo, int d, int h = 0, int mi = 0, int s = 0, uint64_t nanos = 0, Zone zone = kDefaultZone);

// ZONE INFO

int utcOffsetSeconds(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string utcOffsetString(TimePoint tp = now(), Zone zone = kDefaultZone, bool colon = true);
std::string zoneAbbreviation(TimePoint = now(), Zone zone = kDefaultZone);
std::string zoneName(Zone zone = kDefaultZone);

// FORMATTERS

std::string format(TimePoint tp, std::string_view fmt, Zone zone = kDefaultZone);
std::string iso8601(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::SECONDS);
std::string iso8601Basic(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::SECONDS);
std::string rfc3339(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::SECONDS);
std::string rfc2822(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string httpData(TimePoint tp = now());
std::string ctimeStyle(TimePoint tp = now());
std::string syslogTimestamp(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string logTimestamp(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::MILLIS);
std::string datetime(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string fileTimestamp(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::SECONDS);
std::string compactTimestamp(TimePoint tp = now(), Zone zone = kDefaultZone);

// DATES

std::string dateIso(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string dateUs(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string dateEu(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string dateDot(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string dateCompact(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string dateLong(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string dateMedium(TimePoint tp = now(), Zone zone = kDefaultZone);

// TIMES

std::string time24(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::SECONDS);
std::string time24Short(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string time12(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string time12Short(TimePoint tp = now(), Zone zone = kDefaultZone);

// NAMES

std::string weekdayName(TimePoint tp = now(), Zone zone = kDefaultZone, bool abbrev = false);
std::string monthName(TimePoint tp = now(), Zone zone = kDefaultZone, bool abbrev = false);

// CALENDAR VALUES

int year(TimePoint tp = now(), Zone zone = kDefaultZone);
int month(TimePoint tp = now(), Zone zone = kDefaultZone);
int day(TimePoint tp = now(), Zone zone = kDefaultZone);
int hour(TimePoint tp = now(), Zone zone = kDefaultZone);
int minute(TimePoint tp = now(), Zone zone = kDefaultZone);
int second(TimePoint tp = now(), Zone zone = kDefaultZone);
int millisecond(TimePoint tp = now()) noexcept;
int dayOfYear(TimePoint tp = now(), Zone zone = kDefaultZone);
int quarter(TimePoint tp = now(), Zone zone = kDefaultZone);
int weekday(TimePoint tp = now(), Zone zone = kDefaultZone);
int isoWeekday(TimePoint tp = now(), Zone zone = kDefaultZone);

uint64_t yyyymmdd(TimePoint tp = now(), Zone zone = kDefaultZone);
uint32_t hhmmss(TimePoint tp = now(), Zone zone = kDefaultZone);
uint64_t yyyymmddhhmmss(TimePoint tp = now(), Zone zone = kDefaultZone);

uint32_t secondsSinceMidnight(TimePoint tp = now(), Zone zone = kDefaultZone);
uint64_t daysSinceEpoch(TimePoint = now(), Zone zone = kDefaultZone);

double julianDay(TimePoint tp = now()) noexcept;
double modifiedJulianDay(TimePoint tp = now()) noexcept;
double excelSerial(TimePoint tp = now(), Zone zone = kDefaultZone);

std::tuple<int, int, int> isoWeek(TimePoint tp = now(), Zone zone = kDefaultZone);
std::string isoWeekString(TimePoint tp = now(),Zone zone = kDefaultZone, bool withDay = true);

// DURATIONS

std::string durationHuman(std::chrono::nanoseconds d);
std::string durationClock(std::chrono::nanoseconds d, Precision p = Precision::SECONDS);
std::string relative(TimePoint tp, TimePoint ref = now());

/**
 * @brief The adaptive uptime form a router CLI prints: the unit pair that fits
 * the magnitude, so a young neighbour reads "00:03:49" and an old one "6w2d".
 *
 * Under a day it is hh:mm:ss, then "1d02h", "6w2d", "1y2w". Unlike
 * @ref durationClock the hour field does not keep growing, which is what makes
 * a column of uptimes scannable.
 */
std::string durationUptime(std::chrono::seconds d);

/**
 * @brief Whole-second duration in words, largest unit first ("1 hour, 5 minutes").
 *
 * Stops at minutes, since the places that want this are reporting ages rather
 * than measuring. @p sparse drops any interior unit that is zero, so
 * "2 days, 5 minutes" instead of "2 days, 0 hours, 5 minutes"; leading zero
 * units are always dropped either way. Reads "0 minutes" for anything under a
 * minute, which is the spelling a CLI wants for "just now".
 *
 * @ref durationHuman covers sub-second magnitudes and is the one to use for
 * timings; this one is for durations a person quotes.
 */
std::string durationWords(std::chrono::seconds d, bool sparse = false);

std::optional<TimePoint> parseIso8601(std::string_view s, Zone zone = kDefaultZone);

class Stopwatch
{
public:
    using SteadyClock = std::chrono::steady_clock;

    Stopwatch() noexcept;
    void reset() noexcept;
    std::chrono::nanoseconds elapsed() const noexcept;
    std::chrono::nanoseconds lap() noexcept;

    std::string elapsedString() const;

    template <class D>
    double elapsedAs() const noexcept
    {
        return std::chrono::duration<double, typename D::period>(elapsed()).count();
    }

private:
    SteadyClock::time_point startTime;
    SteadyClock::time_point lapTime;
};
} // namespace utils::time

#endif // UTILS_TIME_H
