#pragma once

#include <pcap.h>
#include <iostream>
#include <string>
#include <vector>

class Egress {
public:

    Egress(const std::string& interface);
    ~Egress();

    bool sendPacket(const std::string& base256Str);

private:

    pcap_t* pcap_handle;

    std::vector<unsigned char> base256ToBytes(const std::string& base256Str);
};