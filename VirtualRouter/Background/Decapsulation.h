#pragma once

#include <pcap.h>
#include <cstring>

#include "../Functions.h"
#include "PacketStructure.h"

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
        string gre = Functions::hexToByte("2f");
        string tcp = Functions::hexToByte("06");
        string udp = Functions::hexToByte("11");
        string icmp = Functions::hexToByte("01");
        string igmp = Functions::hexToByte("02");
        string ah = Functions::hexToByte("33");
    } ipv4;
    struct gre {
        string ppp = Functions::hexToByte("880b");
    } gre;
    struct ah {
        string esp = Functions::hexToByte("32");
    } ah;
};

class Packet {
public:
    //Packet(string& packet, bool p);
    Packet(string& packet);

    Functions* function = Functions::getInstance();

    void Inspection(string& packet);
    void Decapsulate();

    PacketInfo packetInfo;
    
private:

    void Ethernet(string& ethernetHeader);
    void Arp(string& arpHeader);
    void Ipv4(string& ivp4Header, uint8_t& ipv4Size);
    void Tcp(string& tcpHeader, uint8_t& tcpSize);
    void Udp(string& udpHeader);
    void Icmp(string& icmpHeader);
    void Igmp(string& igmpHeader);
    void Tls(string& tlsHeader);
    void Mpls(string& mplsHeader);
    void Gre(string& greHeader);
    void Ppp(string& pppHeader);
    void Frame(string& frameHeader);
    void Ah(string& ahHeader, uint8_t& ahSize);
    void Esp(string& espHeader);
    void Vlan(string& vlanHeader);
    void Lldp(string& lldpHeader);

    void L2_Inspection(string& packet);
    void L2_5_Inspection(string& packet);
    void L3_Inspection(string& packet);
    void L4_Inspection(string& packet);

    void L2(string& packet);
    void L2_5(string& packet);
    void L3(string& packet);
    void L4(string& packet);

    Variable variable;

public:

    ethernetHeader ethernet;
    arpHeader arp;
    ipv4Header ipv4;
    tcpHeader tcp;
    udpHeader udp;
    icmpHeader icmp;
    igmpHeader igmp;
    tlsHeader tls;
    mplsHeader mpls;
    greHeade gre;
    pppHeader ppp;
    frameHeader frame;
    ahHeader ah;
    espHeader esp;
    vlanHeader vlan;
    lldpHeader lldp;

private:

    bool hasEthernet = false;
    bool hasArp = false;
    bool hasIpv4 = false;
    bool hasTcp = false;
    bool hasUdp = false;
    bool hasIcmp = false;
    bool hasIgmp = false;
    bool hasTls = false;
    bool hasMpls = false;
    bool hasGre = false;
    bool hasPpp = false;
    bool hasFrame = false;
    bool hasAh = false;
    bool hasEsp = false;
    bool hasVlan = false;
    bool hasLldp = false;

    unsigned long start {0};

    string Gpacket;
    string afterPacket;
    bool options;
    bool print = false;
};
