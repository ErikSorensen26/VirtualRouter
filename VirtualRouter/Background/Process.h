#pragma once

#include "Decapsulation.h"
#include "RoutingTable.h"

using namespace std;

class ProcessPacket {
public:
    ProcessPacket(PacketInfo& packet, string& vrf);

private:
    string currentVrf;
};