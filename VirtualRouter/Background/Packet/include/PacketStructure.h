#pragma once

#include <string>
#include <vector>
#include <any>
#include <typeinfo>

using namespace std;

struct Variable {
    struct ethernet {
        string arp = Functions::hexToByte("0806");
        string ipv4 = Functions::hexToByte("0800");
        string mpls = Functions::hexToByte("8847");
        string vlan = Functions::hexToByte("86dd");
        string lldp = Functions::hexToByte("88cc");
    } ethernet;
    struct ipv4 {
        std::string GetValue() const { return "4"; }
        string gre = Functions::hexToByte("2f");
        string tcp = Functions::hexToByte("06");
        string udp = Functions::hexToByte("11");
        string icmp = Functions::hexToByte("01");
        string igmp = Functions::hexToByte("02");
        string ah = Functions::hexToByte("33");
    } ipv4;
    struct udp {
        struct dhcp {
            string source = Functions::hexToByte("0044");
            string destination = Functions::hexToByte("0043");
        } dhcp;
    } udp;
    struct gre {
        string ppp = Functions::hexToByte("880b");
    } gre;
    struct ah {
        string esp = Functions::hexToByte("32");
    } ah;
    struct mac {
        string broadcast = Functions::hexToByte("ffffffffffff");
    } mac;
    struct ip {
        string broadcast = Functions::hexToByte("ffffffff");
        string source = Functions::hexToByte("00000000");
    } ip;
    struct dhcp {
        struct type {
            string discover = Functions::hexToByte("01");
        } type;
        struct options {
            string type = Functions::hexToByte("35");
            string hostname = Functions::hexToByte("0c");
            string clientID = Functions::hexToByte("3d");
        } options;
        string clientHardwareAddressPadding = Functions::hexToByte("00000000000000000000");
        string serverHostName = Functions::hexToByte("0000000000000000000000000000000000000000000000000000000000000000");
        string bootfile = Functions::hexToByte("00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000");
        string magicCookie = Functions::hexToByte("63825363");
    } dhcp;
};

struct ethernetHeader {
    string 
        sourceMac{},
        destinationMac{},
        type{};
};
struct arpHeader {
    string 
        hardwareType{}, 
        protocolType{},
        hardwareSize{},
        protocolSize{},
        opcode{},
        senderHardwareAddress{},
        senderIpAddress{},
        targetHardwareAddress{},
        targetIpAddress{};
};
struct mplsHeader {
    string bottomLabelStack{};
    string
        label{},
        expBit{},
        TTL{};
};
struct ipv4Header {
    string
        version{},
        headerLength{},
        serviceField{},
        totalLength{},
        identification{},
        TTL{},
        protocol{},
        checksum{},
        sourceAddress{},
        destinationAddress{};

    struct fragmentFlag {
        string reserved{},
            fragment{},
            moreFragment{};
        string fragmentOffset{};
    } fragmentFlag;

    struct options {
        struct type {
            string copy{};
            string 
                classControl{},
                routerAlert{};
        } type;
        string
            length{},
            routerAlert{};
    } options;
};
struct tcpHeader {
    string
        sourcePort{},
        destinationPort{},
        sequenceNumber{},
        ackNumber{},
        headerLength{},
        windowSize{},
        checksum{},
        urgentPointer{};

    struct flags {
        string congestionWindowReduced{},
            ecnEcho{}, urgent{}, acknowledgement{},
            push{}, reset{}, syn{}, fin{};
    } flags;
};
struct udpHeader {
    string 
        sourcePort{},
        destinationPort{},
        length{},
        checksum{};
};
struct icmpHeader {
    string
        type{},
        code{},
        checksum{},
        identifier{},
        sequenceNumber{};
};
struct igmpHeader {
    string
        type{},
        maxRestTime{},
        checksum{},
        multicastAddress{};

    struct v3 {
        string supress{};
        string
            qrv{}, qqic{},
            numSrc{};
    } v3;
};
struct tlsHeader {
    string
        type{},
        version{},
        length{};
};
struct greHeade {
    struct flags {
        string
            checksum{},
            routing{},
            key{},
            seqNum{},
            strictSourceRoute{},
            acknowledgment{};
        string
            recursion{},
            reserved{},
            version{};
    } flags;
    string
        protocol{},
        length{},
        callID{},
        seqNum{};
};
struct pppHeader {
    string
        address{},
        control{},
        protocol{};
};
struct frameHeader {
    struct firstAddress {
        string dlci{}, cr{}, ea{};
    } firstAddress;
    struct secondAddress {
        string dlci{}, fecn{}, becn{}, de{}, ea{};
    } secondAddress;
    string type;
};
struct ahHeader {
    string
        next{},
        length{},
        reserved{},
        spi{},
        sequence{},
        icv{};
};
struct espHeader {
    string spi{}, sequence{};
};
struct vlanHeader {
    string
        priority{},
        dei{},
        id{},
        type{};
};
struct lldpHeader {
    struct TLV {
        uint8_t type;
        uint16_t length;
        string value{};
    };

    TLV chassisID;
    TLV portID;
    TLV ttl;
    TLV portDescription;
    TLV systemName;
    TLV systemDescription;
    TLV systemCapabilities;
    TLV managementAddress;
    TLV organizationallySpecific;
    TLV endOfLLDPDU;
};

struct dhcpHeader {
    string
        boot{},
        hardwareType{},
        hardwareAddressLength{},
        hops{},
        transID{},
        secondsElapsed{},
        clientIP{},
        yourClientIP{},
        nextServerIP{},
        relayAgentIP{},
        clientMacAddress{},
        clientHardwareAddressPadding{},
        serverHostName{},
        bootFile{},
        magicCookie{},
        padding{},
        end{};
    
    struct BootpFlags {
        string broadcast{};
        string reserved{};
    } bootpFlags;

    struct Option {
        string option{}, length{}, value{};
    };

    vector<Option> options{};
};

struct PacketInfo {
    vector<std::any> Layer2;
    vector<std::any> Layer2_5;
    vector<std::any> Layer3;
    vector<std::any> Layer4;
    vector<std::any> Layer5;
};

template<typename T>
bool is_type(const std::any& a) {
    return a.type() == typeid(T);
}