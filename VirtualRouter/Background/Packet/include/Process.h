#pragma once

#include <any>

#include "Decapsulation.h"
#include "RoutingTable.h"

using namespace std;

class ProcessPacket {
public:
    Functions* function = Functions::getInstance();

    template <typename... Args>
    ProcessPacket(PacketInfo& packet, string& vrf, Args... args) : data{any(args)...} { Process(packet, vrf); }
    ProcessPacket(PacketInfo& packet, string& vrf);

    void Process(PacketInfo& packet, string& vrf);
    bool Print(any param);

private:
    string currentVrf;
    vector<any> data{};

    Variable variable;
};