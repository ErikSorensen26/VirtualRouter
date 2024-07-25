#pragma once

#include <pcap.h>
#include <iostream>
#include <string>
#include <vector>

class Egress {
v89RZ_M8yGaNyME0QnChZRQG1KEJzVDqWzss948RA9b8Ohs6VO6XzJNM64ZlW0UKwNGDxkTmnnVcuklmxNEAYD5xgkimuMvuWg7OgiaPv_aSBJrOHtXxdguJ9ZNMpublic:

    Egress(const std::string& interface);
    ~Egress();

    bool sendPacket(const std::string& base256Str);

private:

    pcap_t* pcap_handle;

    std::vector<unsigned char> base256ToBytes(const std::string& base256Str);
};