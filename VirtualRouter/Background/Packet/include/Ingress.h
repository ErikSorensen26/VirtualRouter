#include <iostream>
#include <fstream>
#include <pcap.h>
#include <string>
#include <iomanip>

#include "Que.h"

class Ingress {
public:
    Ingress(const std::string& device, const std::string mask, const int inQueSize);
    ~Ingress();
    int startCapture(const char* filter_exp);
    void stopSnif();

    RingBuffer<std::string> packetQueue;
private:
    pcap_t* pcap_handle;
    bpf_u_int32 subnet;

    static void packetHandler(u_char* user, const struct pcap_pkthdr* pkthdr, const u_char* packet);
    bpf_u_int32 hexStringToNetmask(const std::string& hexString);
};