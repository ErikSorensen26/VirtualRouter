#include <Encapsulation.h>
#include <typeinfo>

Encapsulate::Encapsulate() {}

std::string Encapsulate::Process(PacketInfo& packet, string& encapsulated) {
    std::string packetString{};

    for (auto header : packet.Layer2) {
        if (is_type<ethernetHeader>(header)) {
            const ethernetHeader& eth = std::any_cast<const ethernetHeader&>(header);
            string ethernetString{};
            ethernetString += eth.destinationMac;
            ethernetString += eth.sourceMac;
            ethernetString += eth.type;
            packetString += ethernetString;
        } else if (is_type<pppHeader>(header)) {
            const pppHeader& ppp = std::any_cast<const pppHeader&>(header);
            string pppString{};
            pppString += ppp.address;
            pppString += ppp.control;
            pppString += ppp.protocol;
            packetString += pppString;
        }
    }
    for (auto header : packet.Layer2_5) {
        if (is_type<arpHeader>(header)) {
            const arpHeader& arp = std::any_cast<const arpHeader&>(header);
            string arpString{};
            arpString += arp.hardwareType;
            arpString += arp.protocolType;
            arpString += arp.hardwareSize;
            arpString += arp.protocolSize;
            arpString += arp.opcode;
            arpString += arp.senderHardwareAddress;
            arpString += arp.senderIpAddress;
            arpString += arp.targetHardwareAddress;
            arpString += arp.targetIpAddress;
            packetString += arpString;
        } else if (is_type<mplsHeader>(header)) {
            const mplsHeader& mpls = std::any_cast<const mplsHeader&>(header);
            string mplsString{};
            mplsString += mpls.label;
            mplsString += function->binToHex(mpls.expBit + mpls.bottomLabelStack);
            mplsString += mpls.TTL;
            packetString += function->hexToByte(mplsString);
        } else if (is_type<vlanHeader>(header)) {
            const vlanHeader& vlan = std::any_cast<const vlanHeader&>(header);
            string vlanString{};
            vlanString += vlan.priority;
            vlanString += vlan.dei;
            vlanString += vlan.id;
            vlanString += vlan.type;
            packetString += vlanString;
        } else if (is_type<lldpHeader>(header)) {
            const lldpHeader& lldp = std::any_cast<const lldpHeader&>(header);
            // ew no
        }
    }
    for (auto header : packet.Layer3) {
        if (is_type<ipv4Header>(header)) {
            const ipv4Header& ipv4 = std::any_cast<const ipv4Header&>(header);
            string ipv4String{};
            ipv4String += ipv4.version;
            ipv4String += ipv4.headerLength;
            ipv4String += ipv4.serviceField;
            ipv4String += ipv4.totalLength;
            ipv4String += ipv4.identification;
            ipv4String += function->binToByte(ipv4.fragmentFlag.reserved) + ipv4.fragmentFlag.fragment + ipv4.fragmentFlag.moreFragment + ipv4.fragmentFlag.fragmentOffset;
            ipv4String += ipv4.TTL + ipv4.protocol;
            ipv4String += ipv4.checksum;
            ipv4String += ipv4.sourceAddress;
            ipv4String += ipv4.destinationAddress;
            ipv4String += function->binToByte(ipv4.options.type.copy) + ipv4.options.type.classControl + ipv4.options.type.routerAlert;
            ipv4String += ipv4.options.length;
            ipv4String += ipv4.options.routerAlert;
            packetString += ipv4String;
        } else if (is_type<greHeade>(header)) {
            const greHeade& gre = std::any_cast<const greHeade&>(header);
            string greString{};
            greString += function->binToByte(gre.flags.checksum + gre.flags.routing + gre.flags.key + gre.flags.seqNum + gre.flags.strictSourceRoute + gre.flags.recursion + gre.flags.acknowledgment + gre.flags.recursion + gre.flags.version);
            greString += gre.protocol;
            greString += gre.length;
            greString += gre.callID;
            greString += gre.seqNum;
            packetString += greString;
        } else if (is_type<ahHeader>(header)) {
            const ahHeader& ah = std::any_cast<const ahHeader&>(header);
            string ahString{};
            ahString += ah.next;
            ahString += ah.length;
            ahString += ah.reserved;
            ahString += ah.spi;
            ahString += ah.sequence;
            ahString += ah.icv;
            packetString += ahString;
        } else if (is_type<espHeader>(header)) {
            const espHeader& esp = std::any_cast<const espHeader&>(header);
            string espString{};
            espString += esp.spi;
            espString += esp.sequence;
            packetString += espString;
        } else if (is_type<icmpHeader>(header)) {
            const icmpHeader& icmp = std::any_cast<const icmpHeader&>(header);
            string icmpString{};
            icmpString += icmp.type;
            icmpString += icmp.code;
            icmpString += icmp.checksum;
            icmpString += icmp.identifier;
            icmpString += icmp.sequenceNumber;
            packetString += icmpString;
        } else if (is_type<igmpHeader>(header)) {
            const igmpHeader& igmp = std::any_cast<const igmpHeader&>(header);
            string igmpString;
            igmpString += igmp.type;
            igmpString += igmp.maxRestTime;
            igmpString += igmp.checksum;
            igmpString += igmp.multicastAddress;
            igmpString += function->binToByte(igmp.v3.supress + igmp.v3.qrv + igmp.v3.qqic + igmp.v3.numSrc);
            packetString += igmpString;
        }
    }
    for (auto header : packet.Layer4) {
        if (is_type<tcpHeader>(header)) {
            const tcpHeader& tcp = std::any_cast<const tcpHeader&>(header);
            string tcpString{};
            tcpString += tcp.sourcePort;
            tcpString += tcp.destinationPort;
            tcpString += tcp.sequenceNumber;
            tcpString += tcp.ackNumber;
            tcpString += tcp.headerLength;
            tcpString += tcp.windowSize;
            tcpString += function->binToByte(tcp.flags.congestionWindowReduced + tcp.flags.ecnEcho + tcp.flags.urgent + tcp.flags.acknowledgement + tcp.flags.acknowledgement + tcp.flags.push + tcp.flags.reset + tcp.flags.syn + tcp.flags.fin);
            tcpString += tcp.checksum;
            tcpString += tcp.urgentPointer;
            packetString += tcpString;
        } else if (is_type<udpHeader>(header)) {
            const udpHeader& udp = std::any_cast<const udpHeader&>(header);
            string udpString{};
            udpString += udp.sourcePort;
            udpString += udp.destinationPort;
            udpString += udp.length;
            udpString += udp.checksum;
            packetString += udpString;
        }
    }
    for (auto header : packet.Layer5) {
        if (is_type<dhcpHeader>(header)) {
            const dhcpHeader& dhcp = std::any_cast<const dhcpHeader&>(header);
            string dhcpString{};
            dhcpString += dhcp.boot;
            dhcpString += dhcp.hardwareType;
            dhcpString += dhcp.hops;
            dhcpString += dhcp.transID;
            dhcpString += dhcp.secondsElapsed;
            dhcpString += function->binToByte(dhcp.bootpFlags.broadcast + dhcp.bootpFlags.reserved);
            dhcpString += dhcp.clientIP;
            dhcpString += dhcp.yourClientIP;
            dhcpString += dhcp.nextServerIP;
            dhcpString += dhcp.relayAgentIP;
            dhcpString += dhcp.clientMacAddress;
            dhcpString += dhcp.clientHardwareAddressPadding;
            dhcpString += dhcp.serverHostName;
            dhcpString += dhcp.bootFile;
            dhcpString += dhcp.magicCookie;
            for (dhcpHeader::Option opt : dhcp.options) {
                dhcpString += opt.option;
                dhcpString += opt.length;
                dhcpString += opt.value;
            }
            dhcpString += dhcp.end;
            dhcpString += dhcp.padding;
            packetString += dhcpString;
        }
    }
    return packetString + encapsulated;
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