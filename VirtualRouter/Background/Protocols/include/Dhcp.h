#pragma once

#include <string>
#include <PacketStructure.h>
#include <Functions.h>

using namespace std;

PacketInfo DhcpDiscover(string& hostname, string& mac) {
    Variable variable;
    Functions* function = Functions::getInstance();
    PacketInfo dhcpPacket;
    
    ethernetHeader eth;
    ipv4Header ip;
    udpHeader udp;
    dhcpHeader dhcp;

    eth.destinationMac = variable.mac.broadcast;
    eth.sourceMac = mac;
    eth.type = variable.ethernet.ipv4;

    dhcpPacket.Layer2.push_back(eth);
    
    ip.version = Functions::hexToByte(variable.ipv4.GetValue() + "5");
    ip.serviceField = Functions::hexToByte("10");
    ip.totalLength = Functions::hexToByte("0188");
    ip.identification = Functions::hexToByte("0000");
    ip.fragmentFlag.reserved = false;
    ip.fragmentFlag.fragment = false;
    ip.fragmentFlag.moreFragment = false;
    ip.fragmentFlag.fragment = "0000000000000";
    ip.TTL = Functions::hexToByte("10");
    ip.protocol = variable.ipv4.udp;
    ip.checksum = "";
    ip.sourceAddress = variable.ip.source;
    ip.destinationAddress = variable.ip.broadcast;

    dhcpPacket.Layer3.push_back(ip);

    udp.sourcePort = variable.udp.dhcp.source;
    udp.destinationPort = variable.udp.dhcp.destination;
    udp.length = Functions::hexToByte("0174");
    udp.checksum = "";

    dhcpPacket.Layer4.push_back(udp);

    dhcp.boot = variable.dhcp.type.discover;
    dhcp.hardwareType = Functions::hexToByte("01");
    dhcp.hardwareAddressLength = Functions::hexToByte("06");
    dhcp.hops = Functions::hexToByte("00");
    dhcp.transID = "";
    dhcp.secondsElapsed = Functions::hexToByte("0000");
    dhcp.bootpFlags.broadcast = "0";
    dhcp.bootpFlags.reserved = "000000000000000";
    dhcp.clientIP = variable.ip.source;
    dhcp.yourClientIP = variable.ip.source;
    dhcp.nextServerIP = variable.ip.source;
    dhcp.relayAgentIP = variable.ip.source;
    dhcp.clientMacAddress = mac;
    dhcp.clientHardwareAddressPadding = variable.dhcp.clientHardwareAddressPadding;
    dhcp.serverHostName = variable.dhcp.serverHostName;
    dhcp.bootFile = variable.dhcp.bootfile;
    dhcp.magicCookie = variable.dhcp.magicCookie;

    dhcpHeader::Option messageType;
    messageType.option = variable.dhcp.options.type;
    messageType.length = Functions::hexToByte("01");
    messageType.value = variable.dhcp.type.discover;
    dhcp.options.push_back(messageType);

    dhcpHeader::Option hostName;
    hostName.option = variable.dhcp.options.hostname;
    hostName.length = Functions::hexToByte(function->intToHex(hostname.length()));
    hostName.value = hostname;
    dhcp.options.push_back(hostName);

    dhcpHeader::Option clientID;
    clientID.option = variable.dhcp.options.clientID;
    clientID.length = Functions::hexToByte("07");
    clientID.value = Functions::hexToByte("01" + mac);
    dhcp.options.push_back(clientID);

    dhcpPacket.Layer5.push_back(dhcp);

    return dhcpPacket;
}