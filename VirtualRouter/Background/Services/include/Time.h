#pragma once

#include <string>

using namespace std;

class DoTime {
public:
    DoTime();
    std::string GetTime();

    bool milTime = false;
    bool includeMilliseconds = true;
private:
    bool ntp = false;
};