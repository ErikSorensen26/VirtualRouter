#include <ctime>
#include <iomanip>
#include <string>
#include <chrono>
#include <Time.h>

DoTime::DoTime() {}

std::string DoTime::GetTime() {
    std::time_t now = std::time(nullptr);
    std::tm localTime;

    #ifdef _MSC_VER
    localtime_s(&localTime, &now);
    #else
    localtime_r(&now, &localTime);
    #endif

    auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count() % 1000;

    char buffer[80];
    if (milTime) {
        std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &localTime);
    } else {
        std::strftime(buffer, sizeof(buffer), "%I:%M:%S", &localTime);
    }

    char milli_buffer[8]; // Ensure buffer is large enough
    #ifdef _MSC_VER
    sprintf_s(milli_buffer, ".%03d", static_cast<int>(milliseconds));
    #else
    snprintf(milli_buffer, sizeof(milli_buffer), ".%03d", static_cast<int>(milliseconds));
    #endif

    char bufferEnd[80];
    if (milTime) {
        std::strftime(bufferEnd, sizeof(bufferEnd), " %Z %a %b %d %Y", &localTime);
    } else {
        std::strftime(bufferEnd, sizeof(bufferEnd), " %p %Z %a %b %d %Y", &localTime);
    }

    std::string formattedTime(buffer);
    if (includeMilliseconds) {
        formattedTime += milli_buffer;
    }
    formattedTime += bufferEnd;

    return formattedTime;
}
