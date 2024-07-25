#include "Decapsulation.h"

Packet::Packet(string& packet) {
    print = false;
    Decapsulate(packet);
}

void Packet::Decapsulate(string& packet) {
    Gpacket = packet;

    start = 0;
    if (print) {cout << "Layer 2:" << endl;}
    L2(packet);
    if (print) {cout << "Layer 2.5:" << endl;}
    L2_5(packet);
    if (print) {cout << "Layer 3:" << endl;}
    L3(packet);
    if (print) {cout << "layer 4:" << endl;}
    L4(packet);
    
}

void Packet::L2(string& packet) {
    if (gre.protocol == variable.gre.ppp) {
        string pppHeader = packet.substr(start, 4);
        hasPpp = true;
        Ppp(pppHeader);
        packetInfo.Layer2.push_back(ppp);
        
    } else {
        string ethernetHeader = packet.substr(start, 14);
        hasEthernet = true;
        Ethernet(ethernetHeader);
        packetInfo.Layer2.push_back(ethernet);
    }
}
void Packet::L2_5(string& packet) {
    if (ethernet.type == variable.ethernet.arp) {
        string arpHeader = packet.substr(start, 28);
        hasArp = true;
        Arp(arpHeader);
        packetInfo.Layer2_5.push_back(arp);
    } else if (ethernet.type == variable.ethernet.mpls) {
        string mplsHeader = function->stringToHex(packet.substr(start, 4));
        hasMpls = true;
        Mpls(mplsHeader);
        packetInfo.Layer2_5.push_back(mpls);
    } else if (ethernet.type == variable.ethernet.vlan) {
        string vlanHeader = packet.substr(start, 4);
        hasVlan = true;
        Vlan(vlanHeader);
        packetInfo.Layer2_5.push_back(vlan);
    } else if (ethernet.type == variable.ethernet.lldp) {
        string lldpHeader = packet.substr(start);
        hasLldp = true;
        Lldp(lldpHeader);
        packetInfo.Layer2_5.push_back(lldp);
    }
}
void Packet::L3(string& packet) {

    if (ethernet.type == variable.ethernet.ipv4 || ethernet.type == variable.ethernet.mpls) {
        uint8_t ipv4Size = function->binToDec((function->stringToBin(packet.substr(start, 1))).substr(4, 4)) * 4;
        string ipv4Header = packet.substr(start, ipv4Size);
        hasIpv4 = true;
        Ipv4(ipv4Header, ipv4Size);
        packetInfo.Layer3.push_back(ipv4);

        if (ipv4.protocol == variable.ipv4.gre) {          //&& ipv4.destinationAddress == address  // needs interface address
            string greHeader = packet.substr(start, 12);
            hasGre = true;
            Gre(greHeader);
            packetInfo.Layer3.push_back(gre);
            if (gre.protocol == variable.gre.ppp) {
                string grepacket = packet.substr(start);
                Decapsulate(grepacket);
                return;
            }
        } else if (ipv4.protocol == variable.ipv4.ah)  {
            uint8_t ahSize = (function->binToDec(function->stringToBin(packet.substr(start + 1, 1))) * 4) + 8;
            string ahHeader = packet.substr(start, ahSize);
            hasAh = true;
            Ah(ahHeader, ahSize);
            packetInfo.Layer3.push_back(ah);
            if (ah.next == variable.ah.esp) {
                string espHeader = packet.substr(start);
                hasEsp = true;
                Esp(espHeader);
                packetInfo.Layer3.push_back(esp);
            }
        } else if (ipv4.protocol == variable.ah.esp) {
            string espHeader = packet.substr(start);
            hasEsp = true;
            Esp(espHeader);
            packetInfo.Layer3.push_back(esp);
        } else if (ipv4.protocol == variable.ipv4.icmp) {
            string icmpHeader = packet.substr(start, 8);
            hasIcmp = true;
            Icmp(icmpHeader);
            packetInfo.Layer3.push_back(icmp);
        } else if (ipv4.protocol == variable.ipv4.igmp) {
            string igmpHeader = packet.substr(start);
            hasIgmp = true;
            Igmp(igmpHeader);
            packetInfo.Layer3.push_back(igmp);
        }
    }
}
void Packet::L4(string& packet) {
    if (!hasArp) {
        if (ipv4.protocol == variable.ipv4.tcp) {
            uint8_t tcpSize = function->binToDec((function->stringToBin(packet.substr(start + 12, 1))).substr(0, 4)) * 4;
            string tcpHeader = packet.substr(start, tcpSize);
            hasTcp = true;
            Tcp(tcpHeader, tcpSize);
            packetInfo.Layer4.push_back(tcp);
        } else if (ipv4.protocol == variable.ipv4.udp) {
            string udpHeader = packet.substr(start, 8);
            hasUdp = true;
            Udp(udpHeader);
            packetInfo.Layer4.push_back(udp);
        }
    }
}


void Packet::Ethernet(string& ethernetHeader) {

    ethernet.destinationMac = ethernetHeader.substr(0, 6);
    ethernet.sourceMac = ethernetHeader.substr(6, 6);
    ethernet.type = ethernetHeader.substr(12, 2);
    start += 14;

    if (print) {
        
        cout << "Ethernet:" << endl;
        cout << "Destination Mac: " << function->stringToHex(ethernet.destinationMac) << endl;
        cout << "Source Mac: " << function->stringToHex(ethernet.sourceMac) << endl;
        cout << "Type: " << function->stringToHex(ethernet.type) << endl;

    }

}
void Packet::Arp(string& arpHeader) {

    arp.hardwareType = arpHeader.substr(0, 2);
    arp.protocolType = arpHeader.substr(2, 2);
    arp.hardwareSize = arpHeader.substr(4, 1);
    arp.protocolSize = arpHeader.substr(5, 1);
    arp.opcode = arpHeader.substr(7, 2);
    arp.senderHardwareAddress = arpHeader.substr(9, 6);
    arp.senderIpAddress = arpHeader.substr(15, 4);
    arp.targetHardwareAddress = arpHeader.substr(19, 6);
    arp.targetIpAddress = arpHeader.substr(24, 4);
    start += 28;

    if (print) {
        cout << "ARP Header:" << endl;
        cout << "Hardware Type: " << function->stringToHex(arp.hardwareType) << endl;
        cout << "Protocol Type: " << function->stringToHex(arp.protocolType) << endl;
        cout << "Hardware Size: " << function->stringToHex(arp.hardwareSize) << endl;
        cout << "Protocol Size: " << function->stringToHex(arp.protocolSize) << endl;
        cout << "Opcode: " << function->stringToHex(arp.opcode) << endl;
        cout << "Sender Hardware Address: " << function->stringToHex(arp.senderHardwareAddress) << endl;
        cout << "Sender IP Address: " << function->stringToHex(arp.senderIpAddress) << endl;
        cout << "Target Hardware Address: " << function->stringToHex(arp.targetHardwareAddress) << endl;
        cout << "Target IP Address: " << function->stringToHex(arp.targetIpAddress) << endl;
    }
}
void Packet::Ipv4(string& ipv4Header, uint8_t& ipv4Size) {

    string ipHeader = function->stringToHex(ipv4Header.substr(0, 1));
    ipv4.version = ipHeader.substr(0, 1);
    ipv4.headerLength = ipHeader.substr(1, 1);
    ipv4.serviceField = ipv4Header.substr(1, 1);
    ipv4.totalLength = ipv4Header.substr(2, 2);
    if (this->Gpacket.size() - 14 >= function->hexToNum(ipv4.totalLength)) {} else {return;}
    ipv4.identification = ipv4Header.substr(4, 2);
    ipv4.TTL = ipv4Header.substr(8, 1);
    ipv4.protocol = ipv4Header.substr(9, 1);
    ipv4.checksum = ipv4Header.substr(10, 2);
    ipv4.sourceAddress = ipv4Header.substr(12, 4);
    ipv4.destinationAddress = ipv4Header.substr(16, 4);
    start += ipv4Size;

    string fragmentFlag = function->stringToBin(ipv4Header.substr(6, 2));

    ipv4.fragmentFlag.reserved = function->stringToBool(fragmentFlag.substr(0, 1));
    ipv4.fragmentFlag.fragment = function->stringToBool(fragmentFlag.substr(1, 1));
    ipv4.fragmentFlag.moreFragment = function->stringToBool(fragmentFlag.substr(2, 1));
    ipv4.fragmentFlag.fragmentOffset = fragmentFlag.substr(3, 5);

    if (print) {

        cout << "IPv4 Header:" << endl;
        cout << "Version: " << ipv4.version << endl;
        cout << "Header Length: " << ipv4.headerLength << endl;
        cout << "Service Field: " << function->stringToHex(ipv4.serviceField) << endl;
        cout << "Total Length: " << function->hexToNum(function->stringToHex(ipv4.totalLength)) << " " << this->Gpacket.size() << endl;
        cout << "Identification: " << function->stringToHex(ipv4.identification) << endl;
        cout << "TTL: " << function->stringToHex(ipv4.TTL) << endl;
        cout << "Protocol: " << function->stringToHex(ipv4.protocol) << endl;
        cout << "Checksum: " << function->stringToHex(ipv4.checksum) << endl;
        cout << "Source Address: " << function->stringToHex(ipv4.sourceAddress) << endl;
        cout << "Destination Address: " << function->stringToHex(ipv4.destinationAddress) << endl;
        cout << "Fragment Flags:" << endl;
        cout << "  Reserved: " << ipv4.fragmentFlag.reserved << endl;
        cout << "  Fragment: " << ipv4.fragmentFlag.fragment << endl;
        cout << "  More Fragment: " << ipv4.fragmentFlag.moreFragment << endl;
        cout << "  Fragment Offset: " << ipv4.fragmentFlag.fragmentOffset << endl;

    }

    if (ipv4Size > 20) {

        string type = function->stringToBin(ipv4Header.substr(20, 1));
        ipv4.options.type.copy = function->stringToBool(type.substr(0, 1));
        ipv4.options.type.classControl = type.substr(1, 2);
        ipv4.options.type.routerAlert = type.substr(3, 5);
        ipv4.options.length = ipv4Header.substr(21, 1);
        ipv4.options.routerAlert = ipv4Header.substr(22, 1);

        if (print) {

            cout << "Options:" << endl;
            cout << "  Type:" << endl;
            cout << "    Copy: " << ipv4.options.type.copy << endl;
            cout << "    Class Control: " << ipv4.options.type.classControl << endl;
            cout << "    Router Alert: " << ipv4.options.type.routerAlert << endl;
            cout << "  Length: " << ipv4.options.length << endl;
            cout << "  Router Alert: " << ipv4.options.routerAlert << endl;

        }
    }
}
void Packet::Mpls(string& mplsHeader) {

    mpls.label = function->hexToBin(mplsHeader.substr(0, 5));
    mpls.expBit = (function->hexToBin(mplsHeader.substr(5, 1))).substr(0, 3);
    mpls.bottomLabelStack = function->stringToBool((function->hexToBin(mplsHeader.substr(5, 1))).substr(3, 1));
    mpls.TTL = mplsHeader.substr(6, 2);
    start += 4;
    
    if (print) {

        cout << "MPLS Header:" << endl;
        cout << "Label: " << mpls.label << endl;
        cout << "Exp Bit: " << mpls.expBit << endl;
        cout << "Bottom Label Stack: " << mpls.bottomLabelStack << endl;
        cout << "TTL: " << mpls.TTL << endl;

    }
}
void Packet::Tcp(string& tcpHeader, uint8_t& tcpSize) {

    tcp.sourcePort = tcpHeader.substr(0, 2);
    tcp.destinationPort = tcpHeader.substr(2, 2);
    tcp.sequenceNumber = tcpHeader.substr(4, 4);
    tcp.ackNumber = tcpHeader.substr(8, 4);
    tcp.headerLength = tcpHeader.substr(12, 1);
    tcp.windowSize = tcpHeader.substr(14, 2);
    tcp.checksum = tcpHeader.substr(16, 2);
    tcp.urgentPointer = tcpHeader.substr(18, 2);
    start += tcpSize;

    string flags = function->stringToBin(tcpHeader.substr(13, 1));

    tcp.flags.congestionWindowReduced = function->stringToBool(flags.substr(0, 1));
    tcp.flags.ecnEcho = function->stringToBool(flags.substr(1, 1));
    tcp.flags.urgent = function->stringToBool(flags.substr(2, 1));
    tcp.flags.acknowledgement = function->stringToBool(flags.substr(3, 1));
    tcp.flags.push = function->stringToBool(flags.substr(4, 1));
    tcp.flags.reset = function->stringToBool(flags.substr(5, 1));
    tcp.flags.syn = function->stringToBool(flags.substr(6, 1));
    tcp.flags.fin = function->stringToBool(flags.substr(7, 1));

    if (print) {
    
        cout << "TCP Header:" << endl;
        cout << "Source Port: " << function->stringToHex(tcp.sourcePort) << endl;
        cout << "Destination Port: " << function->stringToHex(tcp.destinationPort) << endl;
        cout << "Sequence Number: " << function->stringToHex(tcp.sequenceNumber) << endl;
        cout << "Ack Number: " << function->stringToHex(tcp.ackNumber) << endl;
        cout << "Header Length: " << function->stringToHex(tcp.headerLength) << endl;
        cout << "Window Size: " << function->stringToHex(tcp.windowSize) << endl;
        cout << "Checksum: " << function->stringToHex(tcp.checksum) << endl;
        cout << "Urgent Pointer: " << function->stringToHex(tcp.urgentPointer) << endl;
        cout << "Flags:" << endl;
        cout << "  Congestion Window Reduced: " << tcp.flags.congestionWindowReduced << endl;
        cout << "  ECN Echo: " << tcp.flags.ecnEcho << endl;
        cout << "  Urgent: " << tcp.flags.urgent << endl;
        cout << "  Acknowledgement: " << tcp.flags.acknowledgement << endl;
        cout << "  Push: " << tcp.flags.push << endl;
        cout << "  Reset: " << tcp.flags.reset << endl;
        cout << "  SYN: " << tcp.flags.syn << endl;
        cout << "  FIN: " << tcp.flags.fin << endl;

    }
}
void Packet::Udp(string& udpHeader) {

    udp.sourcePort = udpHeader.substr(0, 2);
    udp.destinationPort = udpHeader.substr(2, 2);
    udp.length = udpHeader.substr(4, 2);
    udp.checksum = udpHeader.substr(6, 2);
    start += 8;

    if (print) {

        cout << "UDP Header:" << endl;
        cout << "Source Port: " << function->stringToHex(udp.sourcePort) << endl;
        cout << "Destination Port: " << function->stringToHex(udp.destinationPort) << endl;
        cout << "Length: " << function->stringToHex(udp.length) << endl;
        cout << "Checksum: " << function->stringToHex(udp.checksum) << endl;

    }
}
void Packet::Icmp(string& icmpHeader) {

    icmp.type = icmpHeader.substr(0, 1);
    icmp.code = icmpHeader.substr(1, 1);
    icmp.checksum = icmpHeader.substr(2, 2);
    icmp.identifier = icmpHeader.substr(4, 2);
    icmp.sequenceNumber = icmpHeader.substr(6, 2);
    start += 8;

    if (print) {

        cout << "ICMP Header:" << endl;
        cout << "Type: " << function->stringToHex(icmp.type) << endl;
        cout << "Code: " << function->stringToHex(icmp.code) << endl;
        cout << "Checksum: " << function->stringToHex(icmp.checksum) << endl;
        cout << "Identifier: " << function->stringToHex(icmp.identifier) << endl;
        cout << "Sequence Number: " << function->stringToHex(icmp.sequenceNumber) << endl;

    }
}
void Packet::Igmp(string& igmpHeader) {
    
    igmp.type = igmpHeader.substr(0, 1);
    igmp.maxRestTime = igmpHeader.substr(1, 1);
    igmp.checksum = igmpHeader.substr(2, 2);
    igmp.multicastAddress = igmpHeader.substr(4, 4);
    start += 8;

    if (print) {

        cout << "IGMP Header:" << endl;
        cout << "Type: " << function->stringToHex(igmp.type) << endl;
        cout << "Max Rest Time: " << function->stringToHex(igmp.maxRestTime) << endl;
        cout << "Checksum: " << function->stringToHex(igmp.checksum) << endl;
        cout << "Multicast Address: " << function->stringToHex(igmp.multicastAddress) << endl;

    }

    if (igmpHeader.size() == 12) {

        igmp.v3.supress = function->stringToBool((function->stringToBin(igmpHeader.substr(8, 1))).substr(5, 1));
        igmp.v3.qrv = (function->stringToBin(igmpHeader.substr(8, 1))).substr(6, 3);
        igmp.v3.qqic = igmpHeader.substr(9, 1);
        igmp.v3.numSrc = igmpHeader.substr(10, 2);
        start += 4;

        if (print) {

            cout << "IGMP v3:" << endl;
            cout << "  Suppress: " << igmp.v3.supress << endl;
            cout << "  QRV: " << igmp.v3.qrv << endl;
            cout << "  QQIC: " << igmp.v3.qqic << endl;
            cout << "  Num Src: " << function->stringToHex(igmp.v3.numSrc) << endl;

        }        
    }
}
void Packet::Gre(string& greHeader) {

    string flags = function->stringToBin(greHeader.substr(0, 2));
    gre.flags.checksum = function->stringToBool(flags.substr(0, 1));
    gre.flags.routing = function->stringToBool(flags.substr(1, 1));
    gre.flags.key = function->stringToBool(flags.substr(2, 1));
    gre.flags.seqNum = function->stringToBool(flags.substr(3, 1));
    gre.flags.strictSourceRoute = function->stringToBool(flags.substr(4, 1));
    gre.flags.recursion = (function->stringToBin(greHeader.substr(0, 2))).substr(5, 3);
    gre.flags.acknowledgment = function->stringToBool(flags.substr(8, 1));
    gre.flags.reserved = (function->stringToBin(greHeader.substr(0, 2))).substr(9, 4);
    gre.flags.version = (function->stringToBin(greHeader.substr(0, 2))).substr(13, 3);
    gre.protocol = greHeader.substr(2, 2);
    gre.length = greHeader.substr(4, 2);
    gre.callID = greHeader.substr(6, 2);
    gre.seqNum = greHeader.substr(8, 4);
    start += 12;

    if (print) {

        cout << "Gre: " << endl;
        cout << "Flags: " << endl;
        cout << "   Checksum: " << gre.flags.checksum << endl;
        cout << "   Routing: " << gre.flags.routing << endl;
        cout << "   Key: " << gre.flags.key << endl;
        cout << "   Sequence Number: " << gre.flags.seqNum << endl;
        cout << "   Strict Source Route: " << gre.flags.strictSourceRoute << endl;
        cout << "   Recursion: " << gre.flags.recursion << endl;
        cout << "   Acknowledgment: " << gre.flags.acknowledgment << endl;
        cout << "   Reserved: " << gre.flags.reserved << endl;
        cout << "   Version: " << gre.flags.version << endl;
        cout << "Protocol: " << function->stringToHex(gre.protocol) << endl;
        cout << "Length: " << function->stringToHex(gre.length) << endl;
        cout << "Call ID: " << function->stringToHex(gre.callID) << endl;
        cout << "Sequence Number: " << function->stringToHex(gre.seqNum) << endl;

    }
}
void Packet::Ppp(string& pppHeader) {

    ppp.address = pppHeader.substr(0, 1);
    ppp.control = pppHeader.substr(1, 1);
    ppp.protocol = pppHeader.substr(2, 2);
    start += 4;

    if (print) {

        cout << "PPP: " << endl;
        cout << "Address: " << function->stringToHex(ppp.address) << endl;
        cout << "Control: " << function->stringToHex(ppp.control) << endl;
        cout << "Protocol: " << function->stringToHex(ppp.protocol) << endl;

    }
}
void Packet::Frame(string& frameHeader) {

    string relay = function->stringToBin(frameHeader.substr(0, 1));
    frame.firstAddress.dlci = function->binToHex(relay.substr(0, 6));
    frame.firstAddress.cr = relay.substr(6, 1);
    frame.firstAddress.ea = relay.substr(7, 1);
    relay = function->stringToBin(frameHeader.substr(1, 1));
    frame.secondAddress.dlci = function->binToHex(relay.substr(0, 4));
    frame.secondAddress.fecn = relay.substr(4, 1);
    frame.secondAddress.becn = relay.substr(5, 1);
    frame.secondAddress.de = relay.substr(6, 1);
    frame.secondAddress.ea = relay.substr(7, 1);
    frame.type = frameHeader.substr(2, 2);
    start += 4;

    if (print) {

        cout << "Frame Relay:" << endl;
        cout << "First DLCI: " << frame.firstAddress.dlci << endl;
        cout << "First CR: " << frame.firstAddress.cr << endl;
        cout << "First EA: " << frame.firstAddress.ea << endl;
        cout << "Second DLCI: " << frame.secondAddress.dlci << endl;
        cout << "Second FECN: " << frame.secondAddress.fecn << endl;
        cout << "Second BECN: " << frame.secondAddress.becn << endl;
        cout << "Second DE: " << frame.secondAddress.de << endl;
        cout << "Second EA: " << frame.secondAddress.ea << endl;
        cout << "Type: " << function->stringToHex(frame.type) << endl;

    }

}
void Packet::Ah(string& ahHeader, uint8_t& ahSize) {

    ah.next = ahHeader.substr(0, 1);
    ah.length = ahHeader.substr(1, 1);
    ah.reserved = ahHeader.substr(2, 2);
    ah.spi = ahHeader.substr(4, 4);
    ah.sequence = ahHeader.substr(8, 4);
    ah.icv = ahHeader.substr(12);
    start += ahSize;

    if (print) {

        cout << "AH:" << endl;
        cout << "Next: " << function->stringToHex(ah.next) << endl;
        cout << "Length: " << function->stringToHex(ah.length) << endl;
        cout << "Reserved: " << function->stringToHex(ah.reserved) << endl;
        cout << "AH SPI: " << function->stringToHex(ah.spi) << endl;
        cout << "AH Sequence: " << function->stringToHex(ah.sequence) << endl;
        cout << "AH ICV: " << function->stringToHex(ah.icv) << endl;

    }

}
void Packet::Esp(string& espHeader) {
    
    esp.spi = espHeader.substr(0, 4);
    esp.sequence = espHeader.substr(4, 4);
    start =+ 8;

    if (print) {

        cout << "ESP: " << endl;
        cout << "ESP SPI: " << function->stringToHex(esp.spi) << endl;
        cout << "ESP Sequence: " << function->stringToHex(esp.sequence) << endl;

    }
}
void Packet::Vlan(string& vlanHeader) {

    string vlans = function->stringToBin(vlanHeader.substr(0, 2));
    vlan.priority = vlans.substr(0, 3);
    vlan.dei = vlans.substr(3, 1);
    vlan.id = function->binToHex(vlans.substr(4, 12));
    vlan.type = vlanHeader.substr(2, 2);
    start += 4;

    if (print) {

        cout << "Vlan: " << endl;
        cout << "Priority: " << vlan.priority << endl;
        cout << "DEI: " << vlan.dei << endl;
        cout << "ID: " << vlan.id << endl;
        cout << "Type: " << function->stringToHex(vlan.type) << endl;

    }

}
void Packet::Lldp(string& lldpHeader) {

    uint16_t pos = 0;
    while (pos < lldpHeader.size()) {

        lldpHeader::TLV tlv;

        uint16_t typeLength = (lldpHeader[pos] << 8) | lldpHeader[pos + 1];
        string sec = function->stringToBin(lldpHeader.substr(pos, 2));
        tlv.type = function->binToDec(sec.substr(0, 7));
        tlv.length = function->binToDec(sec.substr(7, 9));
        pos += 2;

        tlv.value = lldpHeader.substr(pos, tlv.length);
        pos += tlv.length;

        switch (tlv.type) {
            case 1:
                lldp.chassisID = tlv;
                break;
            case 2:
                lldp.portID = tlv;
                break;
            case 3:
                lldp.ttl = tlv;
                break;
            case 4:
                lldp.portDescription = tlv;
                break;
            case 5:
                lldp.systemName = tlv;
                break;
            case 6:
                lldp.systemDescription = tlv;
                break;
            case 7:
                lldp.systemCapabilities = tlv;
                break;
            case 8:
                lldp.managementAddress = tlv;
                break;
            case 127:
                lldp.organizationallySpecific = tlv;
                break;
            case 0:
                lldp.endOfLLDPDU = tlv;
                break;
            default:
                break;
        }
        if (tlv.type == 0) {
            break;
        }
    }

    if (print) {

        cout << "LLDP Frame:" << endl;
        cout << "Chassis ID: " << lldp.chassisID.value << endl;
        cout << "Port ID: " << lldp.portID.value << endl;
        cout << "TTL: " << lldp.ttl.value << endl;
        cout << "Port Description: " << lldp.portDescription.value << endl;
        cout << "System Name: " << lldp.systemName.value << endl;
        cout << "System Description: " << lldp.systemDescription.value << endl;
        cout << "System Capabilities: " << lldp.systemCapabilities.value << endl;
        cout << "Management Address: " << lldp.managementAddress.value << endl;
        cout << "Organizationally Specific: " << lldp.organizationallySpecific.value << endl;
        cout << "End of LLDPDU" << endl;

    }
}



