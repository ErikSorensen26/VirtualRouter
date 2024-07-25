#include "Process.h"

ProcessPacket::ProcessPacket(PacketInfo& packet, string& vrf) {
    currentVrf = vrf;

    for (auto header : packet.Layer2) {
        if (is_type<ethernetHeader>(header)) {
            cout << "THIS IS ETHERNET" << endl;
        } else if (is_type<pppHeader>(header)) {
            cout << "THIS IS PPP" << endl;
        }
    }
    for (auto header : packet.Layer2_5) {
        if (is_type<arpHeader>(header)) {
            cout << "THIS IS ARP" << endl;
        } else if (is_type<mplsHeader>(header)) {
            cout << "THIS IS MPLS" << endl;
        } else if (is_type<vlanHeader>(header)) {
            cout << "THIS IS VLAN" << endl;
        } else if (is_type<lldpHeader>(header)) {
            cout << "THIS IS LLDP" << endl;
        }
    }
    for (auto header : packet.Layer3) {
        if (is_type<ipv4Header>(header)) {
            cout << "THIS IS IPV4" << endl;
        } else if (is_type<greHeade>(header)) {
            cout << "THIS IS GRE" << endl;
        } else if (is_type<ahHeader>(header)) {
            cout << "THIS IS AH" << endl;
        } else if (is_type<espHeader>(header)) {
            cout << "THIS IS ESP" << endl;
        } else if (is_type<icmpHeader>(header)) {
            cout << "THIS IS ICMP" << endl;
        } else if (is_type<igmpHeader>(header)) {
            cout << "THIS IS IGMP" << endl;
        }
    }
    for (auto header : packet.Layer4) {
        if (is_type<tcpHeader>(header)) {
            cout << "THIS IS TCP" << endl;
        } else if (is_type<udpHeader>(header)) {
            cout << "THIS IS UDP" << endl;
        }
    }
}