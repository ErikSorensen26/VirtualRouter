/**
 * @file Time.h
 * @brief Wall-clock and monotonic time helpers: epoch conversions, formatters, calendar fields and duration renderers.
 * @ingroup UTILS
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

/**
 * @brief Which wall clock a calendar field or a formatted text is read from.
 *
 * A TimePoint is an absolute instant; the zone only decides how it is broken into a date and a time of day.
 */
enum class Zone
{
    UTC,  ///< Coordinated Universal Time, with no daylight-saving offset.
    LOCAL ///< The machine's local zone, including its daylight-saving rules.
};

/**
 * @brief How many fractional-second digits a formatter prints.
 *
 * Formatters that take a Precision append the fraction after the seconds field; SECONDS prints none.
 */
enum class Precision
{
    SECONDS, ///< No fraction.
    MILLIS,  ///< Three digits.
    MICROS,  ///< Six digits.
    NANOS    ///< Nine digits.
};

/**
 * @brief The zone every function uses when its zone parameter is left out: the machine's local zone.
 */
inline constexpr Zone kDefaultZone = Zone::LOCAL;

// CALENDAR HELPERS

/**
 * @brief Tells whether a year has a February 29th.
 *
 * Uses the Gregorian rule, extended backwards before its introduction: divisible by 4, except centuries that are not
 * divisible by 400.
 *
 * @param y Year, such as 2028.
 * @return True for a leap year, so 2000 and 2028 are leap years and 1900 and 2026 are not.
 */
constexpr bool isLeapYear(int y) noexcept { return std::chrono::year{y}.is_leap(); }

/**
 * @brief Counts the days in a year.
 *
 * @param y Year, such as 2028.
 * @return 366 when isLeapYear() is true for @p y, otherwise 365.
 */
constexpr int daysInYear(int y) noexcept { return isLeapYear(y) ? 366 : 365; }

/**
 * @brief Counts the days in one month of a year.
 *
 * @param y Year, which decides the length of February.
 * @param m Month, 1 for January to 12 for December. A value outside that range gives an unspecified result.
 * @return 28 to 31: 29 for February of a leap year, 28 for February otherwise.
 */
constexpr int daysInMonth(int y, int m) noexcept
{
    return static_cast<int>(static_cast<unsigned>(
        (std::chrono::year{y} /  std::chrono::month{static_cast<unsigned>(m)} / std::chrono::last).day()));
}

// CURRENT TIME & NUMERIC EPOCH

/**
 * @brief Reads the system wall clock.
 *
 * @return The current instant on the system clock. It can jump when the clock is set, so use monotonicNanos() or a
 *         Stopwatch to measure an interval.
 */
TimePoint now() noexcept;

/**
 * @brief Converts an instant to whole seconds since the Unix epoch (1970-01-01T00:00:00Z).
 *
 * The result is floored. It is unsigned, so an instant before the epoch is not representable.
 *
 * @param tp The instant to convert.
 * @return Seconds since the epoch.
 */
uint64_t unixSeconds(TimePoint tp = now()) noexcept;

/**
 * @brief Converts an instant to whole milliseconds since the Unix epoch, floored.
 *
 * @param tp The instant to convert.
 * @return Milliseconds since the epoch.
 */
uint64_t unixMillis(TimePoint tp = now()) noexcept;

/**
 * @brief Converts an instant to whole microseconds since the Unix epoch, floored.
 *
 * @param tp The instant to convert.
 * @return Microseconds since the epoch.
 */
uint64_t unixMicros(TimePoint tp = now()) noexcept;

/**
 * @brief Converts an instant to whole nanoseconds since the Unix epoch, floored.
 *
 * @param tp The instant to convert.
 * @return Nanoseconds since the epoch, limited by the system clock's own resolution.
 */
uint64_t unixNanos(TimePoint tp = now()) noexcept;

/**
 * @brief Converts an instant to seconds since the Unix epoch, keeping the fraction.
 *
 * A double has 53 bits of mantissa, so for timestamps in the current era the smallest step it can represent is
 * roughly a quarter of a microsecond; finer parts of the instant are rounded away.
 *
 * @param tp The instant to convert.
 * @return Seconds since the epoch including the fraction, such as 1792501445.123456. Negative before the epoch.
 */
double unixSecondsf(TimePoint tp = now()) noexcept;

// MONOTONIC CLOCK

/**
 * @brief Reads the steady clock in nanoseconds.
 *
 * The steady clock never goes backwards and is not affected by the wall clock being set, but its zero point is
 * arbitrary: only the difference between two readings means anything.
 *
 * @return Nanoseconds since the steady clock's own origin.
 */
uint64_t monotonicNanos() noexcept;

/**
 * @brief Reads the steady clock in milliseconds.
 *
 * The steady clock never goes backwards and is not affected by the wall clock being set, but its zero point is
 * arbitrary: only the difference between two readings means anything.
 *
 * @return Milliseconds since the steady clock's own origin.
 */
uint64_t monotonicMillis() noexcept;

/**
 * @brief Builds an instant from a count of seconds since the Unix epoch.
 *
 * @param s Seconds since 1970-01-01T00:00:00Z.
 * @return The instant @p s seconds after the epoch; unixSeconds() of it gives @p s back.
 */
TimePoint fromUnixSeconds(uint64_t s) noexcept;

/**
 * @brief Builds an instant from a count of milliseconds since the Unix epoch.
 *
 * @param s Milliseconds since 1970-01-01T00:00:00Z.
 * @return The instant @p s milliseconds after the epoch; unixMillis() of it gives @p s back.
 */
TimePoint fromUnixMillis(uint64_t s) noexcept;

/**
 * @brief Builds an instant from a count of microseconds since the Unix epoch.
 *
 * @param s Microseconds since 1970-01-01T00:00:00Z.
 * @return The instant @p s microseconds after the epoch; unixMicros() of it gives @p s back.
 */
TimePoint fromUnixMicros(uint64_t s) noexcept;

/**
 * @brief Builds an instant from a count of nanoseconds since the Unix epoch.
 *
 * @note The name has a lower-case "unix", unlike fromUnixSeconds(), fromUnixMillis() and fromUnixMicros().
 *
 * @param s Nanoseconds since 1970-01-01T00:00:00Z.
 * @return The instant @p s nanoseconds after the epoch, rounded down if the system clock counts in coarser units.
 */
TimePoint fromunixNanos(uint64_t s) noexcept;

/**
 * @brief Builds an instant from a calendar date and a time of day in a zone.
 *
 * The date is checked; the time of day is not, so an hour, minute or second out of range carries into the next unit
 * instead of being refused. For @c Zone::LOCAL, a wall time that occurs twice because clocks were set back resolves to
 * the earlier of the two instants.
 *
 * @param y     Year.
 * @param mo    Month, 1 to 12.
 * @param d     Day of the month, 1 up to the length of that month.
 * @param h     Hour of the day.
 * @param mi    Minute.
 * @param s     Second.
 * @param nanos Nanoseconds within the second.
 * @param zone  Wall clock the fields are read in.
 * @return The instant at which the wall clock of @p zone reads the given date and time. For Zone::UTC the fields are
 *         taken as UTC; for Zone::LOCAL they are taken on the machine's local clock, so the same fields name different
 *         instants on machines in different zones.
 *
 * @throws std::invalid_argument When the month or day does not name a real date, such as February 30th.
 * @throws std::chrono::nonexistent_local_time When a local wall time falls in the hour skipped by a clock change forward.
 */
TimePoint makeTime(int y, int mo, int d, int h = 0, int mi = 0, int s = 0, uint64_t nanos = 0, Zone zone = kDefaultZone);

// ZONE INFO

/**
 * @brief The zone's offset from UTC at an instant.
 *
 * @param tp   The instant; a zone's offset changes with daylight saving.
 * @param zone Zone to read the offset of; UTC always gives 0.
 * @return Seconds east of UTC, so a zone behind UTC is negative.
 */
int utcOffsetSeconds(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The zone's offset from UTC at an instant, written as text.
 *
 * @param tp    The instant.
 * @param zone  Zone to read the offset of.
 * @param colon True for "+hh:mm", false for "+hhmm".
 * @return The signed offset, such as "-07:00" or "+0530".
 */
std::string utcOffsetString(TimePoint tp = now(), Zone zone = kDefaultZone, bool colon = true);

/**
 * @brief The zone's abbreviation at an instant.
 *
 * @param tp   The instant; the abbreviation follows daylight saving.
 * @param zone Zone to name.
 * @return "UTC" for Zone::UTC, otherwise the local zone's abbreviation such as "PDT".
 */
std::string zoneAbbreviation(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The name of a zone.
 *
 * @param zone Zone to name.
 * @return "UTC" for Zone::UTC, otherwise the IANA name of the machine's local zone, such as "America/Los_Angeles".
 */
std::string zoneName(Zone zone = kDefaultZone);

// FORMATTERS

/**
 * @brief Formats an instant with a strftime-style format string.
 *
 * The specifiers are those of std::chrono formatting (`%Y %m %d %H %M %S %a %b %e %I %p` and so on), plus `%L`
 * (milliseconds, 3 digits), `%f` (microseconds, 6 digits), `%N` (nanoseconds, 9 digits), `%z` (offset as +hhmm),
 * `%:z` (offset as +hh:mm) and `%Z` (zone abbreviation). The `E` and `O` modifiers are passed to std::chrono, except
 * that `%Ez` is the offset as +hh:mm. All other characters are copied unchanged. The std::chrono `%S` prints whole
 * seconds only, so a fraction needs `%L`, `%f` or `%N`.
 *
 * @param tp   The instant to format.
 * @param fmt  Format string.
 * @param zone Wall clock the fields are read from.
 * @return @p fmt with every specifier replaced by its value, such as "2026-10-20 13:04:05.123" for
 *         "%Y-%m-%d %H:%M:%S.%L". A literal percent sign cannot be written, because "%%" is rejected.
 *
 * @throws std::format_error When the format ends in a lone '%', or holds a specifier std::chrono does not accept,
 *         which includes "%%".
 */
std::string format(TimePoint tp, std::string_view fmt, Zone zone = kDefaultZone);

/**
 * @brief Formats an instant as ISO 8601 with a zone designator.
 *
 * The fraction, when @p p asks for one, follows the seconds after a '.'. Zone::UTC ends in the literal "Z"; Zone::LOCAL
 * ends in the offset as "+hh:mm", which is "+00:00" for a local zone that is on UTC.
 *
 * @param tp   The instant to format.
 * @param zone Wall clock the fields are read from.
 * @param p    Fractional-second digits to print.
 * @return Text such as "2026-10-20T13:04:05-07:00" for Zone::LOCAL, "2026-10-20T20:04:05Z" for Zone::UTC, and
 *         "2026-10-20T20:04:05.123Z" for Zone::UTC with Precision::MILLIS.
 */
std::string iso8601(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::SECONDS);

/**
 * @brief Formats an instant as the compact ("basic") ISO 8601 form, without separators.
 *
 * The fraction, when @p p asks for one, follows the seconds after a '.'. Zone::UTC ends in the literal "Z"; Zone::LOCAL
 * ends in the offset as "+hhmm".
 *
 * @param tp   The instant to format.
 * @param zone Wall clock the fields are read from.
 * @param p    Fractional-second digits to print.
 * @return Text such as "20261020T130405-0700" for Zone::LOCAL, "20261020T200405Z" for Zone::UTC, and
 *         "20261020T200405.123Z" for Zone::UTC with Precision::MILLIS.
 */
std::string iso8601Basic(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::SECONDS);

/**
 * @brief Formats an instant as an RFC 3339 timestamp.
 *
 * RFC 3339 is a profile of ISO 8601 that requires a zone designator, and this writes the same text iso8601() does.
 *
 * @param tp   The instant to format.
 * @param zone Wall clock the fields are read from.
 * @param p    Fractional-second digits to print.
 * @return Text such as "2026-10-20T13:04:05-07:00", or "2026-10-20T20:04:05.123Z" for Zone::UTC with milliseconds.
 */
std::string rfc3339(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::SECONDS);

/**
 * @brief Formats an instant as an RFC 2822 date, the form email headers use.
 *
 * The day of the month is zero-padded to two digits and the offset is written as "+hhmm".
 *
 * @param tp   The instant to format.
 * @param zone Wall clock the fields are read from.
 * @return Text such as "Tue, 20 Oct 2026 13:04:05 -0700", or "Tue, 20 Oct 2026 20:04:05 +0000" for Zone::UTC.
 */
std::string rfc2822(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief Formats an instant as an HTTP `Date` header value.
 *
 * HTTP dates are always in UTC and always say "GMT", so there is no zone parameter.
 *
 * @param tp The instant to format.
 * @return Text such as "Tue, 20 Oct 2026 13:04:05 GMT".
 */
std::string httpData(TimePoint tp = now());

/**
 * @brief Formats an instant in the layout of C's ctime(), without the trailing newline.
 *
 * The fields are read on the default zone, and the day of the month is space-padded to two characters as ctime() does.
 *
 * @param tp The instant to format.
 * @return Text such as "Tue Oct 20 13:04:05 2026", or "Tue Oct  6 13:04:05 2026" for a one-digit day.
 */
std::string ctimeStyle(TimePoint tp = now());

/**
 * @brief Formats an instant the way syslog stamps a message: no year, and a space-padded day.
 *
 * @param tp   The instant to format.
 * @param zone Wall clock the fields are read from.
 * @return Text such as "Oct 20 13:04:05", or "Oct  5 13:04:05" for a one-digit day, which is padded with a space.
 */
std::string syslogTimestamp(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief Formats an instant for a log line: date, time and a fraction, with no zone designator.
 *
 * @param tp   The instant to format.
 * @param zone Wall clock the fields are read from.
 * @param p    Fractional-second digits to print; milliseconds by default.
 * @return Text such as "2026-10-20 13:04:05.123" with the default precision, or "2026-10-20 13:04:05" for
 *         Precision::SECONDS.
 */
std::string logTimestamp(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::MILLIS);

/**
 * @brief Formats an instant as a date and a time of day to the second, with no zone designator.
 *
 * @param tp   The instant to format.
 * @param zone Wall clock the fields are read from.
 * @return Text such as "2026-10-20 13:04:05".
 */
std::string datetime(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief Formats an instant for use inside a file name.
 *
 * The text has no spaces or colons, which file systems and shells handle badly. A fraction, when asked for, is joined
 * with '-' rather than '.'.
 *
 * @param tp   The instant to format.
 * @param zone Wall clock the fields are read from.
 * @param p    Fractional-second digits to print.
 * @return Text such as "2026-10-20_13-04-05", or "2026-10-20_13-04-05-123" with Precision::MILLIS.
 */
std::string fileTimestamp(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::SECONDS);

/**
 * @brief Formats an instant as digits only, to the second.
 *
 * Because the fields are most-significant first and zero-padded, the text sorts in time order.
 *
 * @param tp   The instant to format.
 * @param zone Wall clock the fields are read from.
 * @return Fourteen digits, year then month, day, hour, minute and second, such as "20261020130405".
 */
std::string compactTimestamp(TimePoint tp = now(), Zone zone = kDefaultZone);

// DATES

/**
 * @brief Formats the date of an instant as year-month-day.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return Text such as "2026-10-20".
 */
std::string dateIso(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief Formats the date of an instant in the US order, month first.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return Text such as "10/20/2026".
 */
std::string dateUs(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief Formats the date of an instant in the European order, day first.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return Text such as "20/10/2026".
 */
std::string dateEu(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief Formats the date of an instant with dots, day first.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return Text such as "20.10.2026".
 */
std::string dateDot(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief Formats the date of an instant as digits only.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return Text such as "20261020".
 */
std::string dateCompact(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief Formats the date of an instant with an abbreviated month name.
 *
 * The month is abbreviated to three letters and the day is not padded.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return Text such as "Oct 20, 2026", or "Oct 5, 2026" for a one-digit day.
 */
std::string dateLong(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief Declared for a medium-length written date, but not implemented.
 *
 * Time.cpp defines no dateMedium(), so a call compiles and then fails to link.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date would be read from.
 * @return Nothing: there is no definition to return a value.
 */
std::string dateMedium(TimePoint tp = now(), Zone zone = kDefaultZone);

// TIMES

/**
 * @brief Formats the time of day of an instant on a 24-hour clock.
 *
 * @param tp   The instant.
 * @param zone Wall clock the time is read from.
 * @param p    Fractional-second digits to print.
 * @return Text such as "13:04:05", or "13:04:05.123" with Precision::MILLIS. Hours are 00 to 23.
 */
std::string time24(TimePoint tp = now(), Zone zone = kDefaultZone, Precision p = Precision::SECONDS);

/**
 * @brief Formats the time of day of an instant on a 24-hour clock without seconds.
 *
 * @param tp   The instant.
 * @param zone Wall clock the time is read from.
 * @return Text such as "13:04".
 */
std::string time24Short(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief Formats the time of day of an instant on a 12-hour clock with AM or PM.
 *
 * @param tp   The instant.
 * @param zone Wall clock the time is read from.
 * @return Text such as "01:04:05 PM" or "11:30:00 AM". The hour is zero-padded and runs from 01 to 12.
 */
std::string time12(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief Formats the time of day of an instant on a 12-hour clock with AM or PM, without seconds or hour padding.
 *
 * Midnight is meant to read as hour 12 AM and noon as hour 12 PM.
 *
 * @param tp   The instant.
 * @param zone Wall clock the time is read from.
 * @return Text such as "1:04 PM" or "11:30 AM"; the minute is zero-padded and the hour is not.
 */
std::string time12Short(TimePoint tp = now(), Zone zone = kDefaultZone);

// NAMES

/**
 * @brief The English name of the day of the week of an instant.
 *
 * @param tp     The instant.
 * @param zone   Wall clock the date is read from.
 * @param abbrev True for the three-letter form.
 * @return "Tuesday", or "Tue" when @p abbrev is set.
 */
std::string weekdayName(TimePoint tp = now(), Zone zone = kDefaultZone, bool abbrev = false);

/**
 * @brief The English name of the month of an instant.
 *
 * @param tp     The instant.
 * @param zone   Wall clock the date is read from.
 * @param abbrev True for the three-letter form.
 * @return "October", or "Oct" when @p abbrev is set.
 */
std::string monthName(TimePoint tp = now(), Zone zone = kDefaultZone, bool abbrev = false);

// CALENDAR VALUES

/**
 * @brief The calendar year of an instant.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return The year, such as 2026.
 */
int year(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The month of the year of an instant.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return 1 for January to 12 for December.
 */
int month(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The day of the month of an instant.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return 1 to 31.
 */
int day(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The hour of the day of an instant.
 *
 * @param tp   The instant.
 * @param zone Wall clock the time is read from.
 * @return 0 to 23.
 */
int hour(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The minute of the hour of an instant.
 *
 * @param tp   The instant.
 * @param zone Wall clock the time is read from.
 * @return 0 to 59.
 */
int minute(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The second of the minute of an instant.
 *
 * Declared as second() but defined in Time.cpp as seconds(), so a call to this name compiles and then fails to link.
 *
 * @param tp   The instant.
 * @param zone Wall clock the time is read from.
 * @return 0 to 59.
 */
int second(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The millisecond within the second of an instant.
 *
 * The fraction is the same in every zone, so there is no zone parameter. Declared as millisecond() but defined in
 * Time.cpp as milliseconds(), so a call to this name compiles and then fails to link.
 *
 * @param tp The instant.
 * @return 0 to 999.
 */
int millisecond(TimePoint tp = now()) noexcept;

/**
 * @brief The day of the year of an instant.
 *
 * Declared but not defined: Time.cpp has no dayOfYear(), so a call compiles and then fails to link.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return 1 for January 1st, up to 365 or 366 for December 31st.
 */
int dayOfYear(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The quarter of the year of an instant.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return 1 for January to March, up to 4 for October to December.
 */
int quarter(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The day of the week of an instant, numbered from Sunday.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return 0 for Sunday to 6 for Saturday. isoWeekday() numbers from Monday instead.
 */
int weekday(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The day of the week of an instant, numbered the ISO 8601 way.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return 1 for Monday to 7 for Sunday. weekday() numbers from Sunday instead.
 */
int isoWeekday(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The date of an instant packed into one decimal number, year first.
 *
 * The digits are year, month and day with the month and day zero-padded, so the numbers sort in date order.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return The date as an eight-digit number, such as 20261020 for 20 October 2026.
 */
uint64_t yyyymmdd(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The time of day of an instant packed into one decimal number.
 *
 * @param tp   The instant.
 * @param zone Wall clock the time is read from.
 * @return Hour, minute and second as one number, such as 130405 for 13:04:05. The leading zeros of a number are
 *         not kept, so 00:04:05 is 405.
 */
uint32_t hhmmss(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The date and time of day of an instant packed into one decimal number.
 *
 * @param tp   The instant.
 * @param zone Wall clock the fields are read from.
 * @return The date and the time as one fourteen-digit number, such as 20261020130405 for 13:04:05 on 20 October 2026.
 */
uint64_t yyyymmddhhmmss(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief How far into the day an instant is.
 *
 * Counts the wall clock's own fields (hours times 3600, plus minutes times 60, plus seconds), not the time that has
 * really elapsed, so on a day when a clock change happens it differs from the true elapsed time after the change.
 *
 * @param tp   The instant.
 * @param zone Wall clock whose midnight is meant.
 * @return 0 for 00:00:00 up to 86399 for 23:59:59.
 */
uint32_t secondsSinceMidnight(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The number of whole days from 1970-01-01 to the date of an instant.
 *
 * The date is read on the given wall clock, so the same instant can fall on different days in different zones. The
 * result is unsigned, so a date before 1970 is not representable.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return 0 for 1970-01-01, 1 for 1970-01-02, and so on; the time of day is ignored.
 */
uint64_t daysSinceEpoch(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The Julian day number of an instant, with the fraction of the day.
 *
 * The Julian day starts at noon UTC, so the value has a .5 fraction at midnight UTC.
 *
 * @param tp The instant.
 * @return Days, with the fraction of the day, since noon UTC on 24 November 4714 BC in the proleptic Gregorian calendar
 *         (year -4713 in astronomical numbering), which is the Julian day epoch. 1970-01-01T00:00:00Z is 2440587.5.
 */
double julianDay(TimePoint tp = now()) noexcept;

/**
 * @brief The modified Julian day of an instant, with the fraction of the day.
 *
 * The modified Julian day starts at midnight UTC and is the Julian day minus 2400000.5.
 *
 * @param tp The instant.
 * @return Days, with the fraction of the day, since midnight UTC on 1858-11-17. 1970-01-01T00:00:00Z is 40587.0.
 */
double modifiedJulianDay(TimePoint tp = now()) noexcept;

/**
 * @brief The spreadsheet serial date of an instant.
 *
 * Uses the 1900 date system, in which day 1 is 1900-01-01 and the fraction is the time of day. The wall clock of
 * @p zone decides the date and time, so the same instant gives different serials in different zones.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date and time are read from.
 * @return The serial date with the fraction of the day, such as 25569.0 for 1970-01-01 00:00:00 on the chosen wall clock.
 */
double excelSerial(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The ISO 8601 week date of an instant.
 *
 * Weeks start on Monday and week 1 is the week that contains January 4th, so the first days of January can belong to
 * the last week of the previous year, and the last days of December to week 1 of the next.
 *
 * @param tp   The instant.
 * @param zone Wall clock the date is read from.
 * @return {ISO year, week of that year (1 to 53), ISO day of the week (1 for Monday to 7 for Sunday)}. The ISO year
 *         can differ from the calendar year near January 1st.
 */
std::tuple<int, int, int> isoWeek(TimePoint tp = now(), Zone zone = kDefaultZone);

/**
 * @brief The ISO 8601 week date of an instant as text.
 *
 * @param tp      The instant.
 * @param zone    Wall clock the date is read from.
 * @param withDay True to append the ISO day of the week.
 * @return The ISO year, a 'W', the two-digit week and, when @p withDay is set, the ISO day of the week: "2026-W43-2" for
 *         Tuesday 20 October 2026, or "2026-W43" without the day. The year is the ISO year, not the calendar year.
 */
std::string isoWeekString(TimePoint tp = now(),Zone zone = kDefaultZone, bool withDay = true);

// DURATIONS

/**
 * @brief Writes a measured duration at the scale that suits its size.
 *
 * Under a minute the value is a number in the largest unit that keeps it at or above 1: whole nanoseconds, or two decimal
 * places of microseconds, milliseconds or seconds. From a minute up it is whole units, largest first, with no fractions.
 * Meant for timings and benchmarks; durationUptime() and durationWords() are for durations a person quotes.
 *
 * @param d The duration to write.
 * @return Text such as "850ns", "1.50us", "12.34ms" or "3.20s" under a minute, and "1m 5s", "2h 3m 4s" or "1d 2h 3m 4s"
 *         from a minute up. The day and hour fields appear only when needed, and the hour appears as "0h" in a day
 *         that has no whole hours. A negative duration has a leading '-'.
 */
std::string durationHuman(std::chrono::nanoseconds d);

/**
 * @brief Writes a duration as a clock reading.
 *
 * The hour field has at least two digits and keeps growing past 24, so 90 minutes is "01:30:00" and 100 hours is
 * "100:00:00". The seconds are truncated, not rounded.
 *
 * @param d The duration to write.
 * @param p Fractional-second digits to append after a '.'; none for SECONDS.
 * @return Text such as "01:30:00", or "01:30:00.250" with Precision::MILLIS. A negative duration has a leading '-'.
 */
std::string durationClock(std::chrono::nanoseconds d, Precision p = Precision::SECONDS);

/**
 * @brief Writes how long ago, or how far ahead, an instant is.
 *
 * Picks the largest unit that fits (year, month, week, day, hour, minute or second) and truncates to a whole number of
 * it. The units are approximate: a month is 30 days and a year is 31,636,000 seconds, about 366 days.
 *
 * @param tp  The instant to describe.
 * @param ref The instant it is compared with.
 * @return Text such as "5 minutes ago" when @p tp is before @p ref, or "in 2 days" when it is after. The unit is
 *         singular for a count of 1 ("1 hour ago"). "now" when the two are less than a second apart.
 */
std::string relative(TimePoint tp, TimePoint ref = now());

/**
 * @brief The adaptive uptime form a router CLI prints: the unit pair that fits
 * the magnitude, so a young neighbour reads "00:03:49" and an old one "6w2d".
 *
 * Under a day it is hh:mm:ss, then "1d02h", "6w2d", "1y2w". Unlike
 * @ref durationClock the hour field does not keep growing, which is what makes
 * a column of uptimes scannable.
 *
 * @param d The uptime to write; a negative value is treated as zero.
 * @return Under a day, "hh:mm:ss" such as "00:03:49". From a day, the day count and hours as "1d02h". From a week, weeks
 *         and days as "6w2d". From a year (365 days), years and weeks as "1y2w". The count in front of a 'd', 'w' or
 *         'y' is not padded; the hours in "1d02h" and every field of "hh:mm:ss" are two digits.
 */
std::string durationUptime(std::chrono::seconds d);

/**
 * @brief Whole-second duration in words, largest unit first ("1 hour, 5 minutes").
 *
 * Stops at minutes, since the places that want this are reporting ages rather
 * than measuring; seconds are discarded. Units that come before the first nonzero one are never written. After that
 * every unit is written, including zero ones, unless @p sparse is set, which leaves out every unit whose count is
 * zero: "2 days, 5 minutes" instead of "2 days, 0 hours, 5 minutes". Reads "0 minutes" for anything under a
 * minute, which is the spelling a CLI wants for "just now".
 *
 * @ref durationHuman covers sub-second magnitudes and is the one to use for
 * timings; this one is for durations a person quotes.
 *
 * @param d      The duration to write.
 * @param sparse True to leave out every unit whose count is zero.
 * @return Units from the largest nonzero one down to minutes, separated by ", ": years (365 days), weeks, days, hours
 *         and minutes, each plural unless its count is 1. Examples: "1 hour, 5 minutes", "2 days, 0 hours, 5 minutes",
 *         "2 days, 5 minutes" with @p sparse, and "0 minutes" under a minute. A negative duration has a leading '-'.
 */
std::string durationWords(std::chrono::seconds d, bool sparse = false);

/**
 * @brief Parses an ISO 8601 date, optionally followed by a time and a zone.
 *
 * Accepts "YYYY-MM-DD", optionally followed by `T`, `t` or a space and "hh:mm", then optionally ":ss" with a '.' fraction
 * (digits past the ninth are ignored), then optionally `Z`, or a sign and an offset of `hh`, `hh:mm` or `hhmm`. A date
 * alone means midnight. Text with no `Z` or offset is read on @p zone. A seconds field of 60 is accepted and carries
 * into the next minute. The whole text must be consumed.
 *
 * @param s    The text to parse.
 * @param zone Wall clock to read the text on when it carries no `Z` or offset.
 * @return The instant, or nullopt when the text is malformed, a field is out of range, or the date does not exist.
 *
 * @throws std::chrono::nonexistent_local_time When there is no offset, @p zone is Zone::LOCAL, and the wall time falls
 *         in the hour skipped by a clock change forward. A wall time that occurs twice resolves to the earlier instant.
 */
std::optional<TimePoint> parseIso8601(std::string_view s, Zone zone = kDefaultZone);

/**
 * @brief Measures elapsed time on the steady clock.
 * @ingroup UTILS
 *
 * Keeps two marks: the start, set at construction and by reset(), and the previous lap, set by lap(). Reading
 * elapsed() never changes either, so it can be polled; lap() moves the lap mark and so measures the gap between its
 * own calls. The steady clock is unaffected by the wall clock being set. A Stopwatch is not thread-safe.
 */
class Stopwatch
{
public:
    using SteadyClock = std::chrono::steady_clock;

    /**
     * @brief Starts timing.
     *
     * Sets both the start mark and the lap mark to the moment of construction.
     */
    Stopwatch() noexcept;

    /**
     * @brief Moves both the start and the lap mark to now.
     *
     * After this, elapsed() and lap() both measure from this call.
     */
    void reset() noexcept;

    /**
     * @brief The time since construction or the last reset().
     *
     * Does not affect the lap mark.
     *
     * @return Nanoseconds from the start mark to now; it grows each time it is read.
     */
    std::chrono::nanoseconds elapsed() const noexcept;

    /**
     * @brief The time since the previous lap(), or since construction or reset() for the first lap.
     *
     * Moves the lap mark to now, so the next lap() starts from here. Does not affect elapsed().
     *
     * @return Nanoseconds from the lap mark to now; the first call returns the same as elapsed() would.
     */
    std::chrono::nanoseconds lap() noexcept;

    /**
     * @brief The time since construction or the last reset(), written for a person.
     *
     * @return The elapsed time at the scale that suits it: "850ns", "1.50us", "12.34ms" or "3.20s" under a minute,
     *         then whole units such as "1m 5s" or "2h 3m 4s".
     */
    std::string elapsedString() const;

    /**
     * @brief The time since construction or the last reset(), as a floating-point number of some unit.
     *
     * Keeps the fraction that elapsed() would truncate away: 12.5 milliseconds is 12.5, not 12.
     *
     * @tparam D A std::chrono duration type that names the unit, such as std::chrono::milliseconds; only its period
     *           is used, so its count is irrelevant.
     * @return The elapsed time divided by one unit of @p D, such as 12.5 for 12.5 ms with milliseconds.
     */
    template <class D>
    double elapsedAs() const noexcept
    {
        return std::chrono::duration<double, typename D::period>(elapsed()).count();
    }

private:
    SteadyClock::time_point startTime; ///< Set at construction and by reset(); the origin elapsed() measures from.
    SteadyClock::time_point lapTime;   ///< Set at construction, by reset() and by lap(); the origin lap() measures from.
};
} // namespace utils::time

#endif // UTILS_TIME_H
