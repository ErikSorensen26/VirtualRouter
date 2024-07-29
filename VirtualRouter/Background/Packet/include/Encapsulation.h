#pragma once

#include "Process.h"

#include <any>

using namespace std;

class Encapsulate {
public:
    Functions* function = Functions::getInstance();

    Encapsulate(PacketInfo& packet);

    void Process(PacketInfo& packet);

private:
    string currentVrf;
    vector<any> data{};
};