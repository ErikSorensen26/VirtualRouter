#pragma once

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

    st

    string ProcessEthernet(ethernetHeader& eth);

    string ProcessIPv4(ipv4Header& ipv4);

    string PricessUdp(udpHeader& udp);

    string ProcessDhcp(dhcpHeader& dhcp);

private:
    string currentVrf;
    vector<any> data{};
};