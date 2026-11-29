/**
 * @file Time.h
 * @brief Duration renderers for the text a router CLI prints.
 * @ingroup UTILS
 */

#ifndef UTILS_TIME_H
#define UTILS_TIME_H

#include <chrono>
#include <string>

namespace utils::time
{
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

// DURATIONS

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
 * @param d      The duration to write.
 * @param sparse True to leave out every unit whose count is zero.
 * @return Units from the largest nonzero one down to minutes, separated by ", ": years (365 days), weeks, days, hours
 *         and minutes, each plural unless its count is 1. Examples: "1 hour, 5 minutes", "2 days, 0 hours, 5 minutes",
 *         "2 days, 5 minutes" with @p sparse, and "0 minutes" under a minute. A negative duration has a leading '-'.
 */
std::string durationWords(std::chrono::seconds d, bool sparse = false);
}

#endif // UTILS_TIME_H
