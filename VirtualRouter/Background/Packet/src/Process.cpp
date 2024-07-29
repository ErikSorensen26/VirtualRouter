#include <Process.h>

ProcessPacket::ProcessPacket(PacketInfo& packet, string& vrf) { Process(packet, vrf); }

void ProcessPacket::Process(PacketInfo& packet, string& vrf) {
    currentVrf = vrf;

    for (auto header : packet.Layer2) {
        if (is_type<ethernetHeader>(header)) {
            if (Print(header)) { cout << "THIS IS ETHERNET" << endl; }
        } else if (is_type<pppHeader>(header)) {
            if (Print(header)) { cout << "THIS IS PPP" << endl; }
        }
    }
    for (auto header : packet.Layer2_5) {
        if (is_type<arpHeader>(header)) {
            if (Print(header)) { cout << "THIS IS ARP" << endl; }
        } else if (is_type<mplsHeader>(header)) {
            if (Print(header)) { cout << "THIS IS MPLS" << endl; }
        } else if (is_type<vlanHeader>(header)) {
            if (Print(header)) { cout << "THIS IS VLAN" << endl; }
        } else if (is_type<lldpHeader>(header)) {
            if (Print(header)) { cout << "THIS IS LLDP" << endl; }
        }
    }
    for (auto header : packet.Layer3) {
        if (is_type<ipv4Header>(header)) {
            if (Print(header)) { cout << "THIS IS IPV4" << endl; }
        } else if (is_type<greHeade>(header)) {
            if (Print(header)) { cout << "THIS IS GRE" << endl; }
        } else if (is_type<ahHeader>(header)) {
            if (Print(header)) { cout << "THIS IS AH" << endl; }
        } else if (is_type<espHeader>(header)) {
            if (Print(header)) { cout << "THIS IS ESP" << endl; }
        } else if (is_type<icmpHeader>(header)) {
            if (Print(header)) { cout << "THIS IS ICMP" << endl; }
        } else if (is_type<igmpHeader>(header)) {
            if (Print(header)) { cout << "THIS IS IGMP" << endl; }
        }
    }
    for (auto header : packet.Layer4) {
        if (is_type<tcpHeader>(header)) {
            if (Print(header)) { cout << "THIS IS TCP" << endl; }
        } else if (is_type<udpHeader>(header)) {
            if (Print(header)) { cout << "THIS IS UDP" << endl; }
        }
    }
}

bool ProcessPacket::Print(any param) {
    if (data.empty()) {
        return true;
    } else {
        for (auto str : data) {
            if (param.type() == str.type()) {
                return true;
            }
        }
    }
    return false;
}

string ProcessPacket::ProcessEthernet(ethernetHeader& eth) {
    return string(eth.destinationMac + eth.sourceMac + eth.type);
}

string ProcessPacket::ProcessIPv4(ipv4Header& ipv4) {
    string header;
    header = ipv4.version + ipv4.headerLength + ipv4.serviceField + ipv4.totalLength + ipv4.identification;
    header += (ipv4.fragmentFlag.reserved) + ipv4.fragmentFlag.fragment + ipv4.fragmentFlag.moreFragment + ipv4.fragmentFlag.fragmentOffset;
     ipv4.TTL + ipv4.protocol + ipv4.checksum + ipv4.sourceAddress + ipv4.destinationAddress + 
}

string ProcessPacket::PricessUdp(udpHeader& udp) {

}

string ProcessPacket::ProcessDhcp(dhcpHeader& dhcp) {

}