#pragma once

#include "Process.h"

#include <any>

using namespace std;

class Encapsulate {
public:
    Functions* function = Functions::getInstance();

    Encapsulate();

    std::string Process(PacketInfo& packet, string& encapsulated);

private:
    string currentVrf;
    vector<any> data{};

    Variable variable;
};