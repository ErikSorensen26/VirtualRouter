#include <Encapsulation.h>
#include <typeinfo>

Encapsulate::Encapsulate(PacketInfo& packet) { Process(packet); }

void Encapsulate::Process(PacketInfo& packet) {
    string packetString{};

    for (auto header : packet.Layer2) {
        if (is_type<ethernetHeader>(header)) {
            packet += header.destinationMac + header.sourceMac + header.type;
        } else if (is_type<pppHeader>(header)) {

        }
    }
    for (auto header : packet.Layer2_5) {
        if (is_type<arpHeader>(header)) {

        } else if (is_type<mplsHeader>(header)) {

        } else if (is_type<vlanHeader>(header)) {

        } else if (is_type<lldpHeader>(header)) {

        }
    }
    for (auto header : packet.Layer3) {
        if (is_type<ipv4Header>(header)) {
            const ipv4Header& ipv4 = std::any_cast<const ipv4Header&>(header);
            packet += header.version + header.headerLength + header.serviceField + header.totalLength + header.identification;
            packet += (function->boolToString(header.));
        } else if (is_type<greHeade>(header)) {

        } else if (is_type<ahHeader>(header)) {

        } else if (is_type<espHeader>(header)) {

        } else if (is_type<icmpHeader>(header)) {

        } else if (is_type<igmpHeader>(header)) {

        }
    }
    for (auto header : packet.Layer4) {
        if (is_type<tcpHeader>(header)) {

        } else if (is_type<udpHeader>(header)) {

        }
    }
}

//string ProcessPacket::EncapsulateEthernet(ethernetHeader& eth) {
//    return string(eth.destinationMac + eth.sourceMac + eth.type);
//}
//
//string ProcessPacket::EncapsulateIPv4(ipv4Header& ipv4) {
//    string header;
//    header = ipv4.version + ipv4.headerLength + ipv4.serviceField + ipv4.totalLength + ipv4.identification;
//    header += (ipv4.fragmentFlag.reserved) + ipv4.fragmentFlag.fragment + ipv4.fragmentFlag.moreFragment + ipv4.fragmentFlag.fragmentOffset;
//     ipv4.TTL + ipv4.protocol + ipv4.checksum + ipv4.sourceAddress + ipv4.destinationAddress + 
//}
//
//string ProcessPacket::EncapsulateUdp(udpHeader& udp) {
//
//}
//
//string ProcessPacket::EncapsulateDhcp(dhcpHeader& dhcp) {
//
//}