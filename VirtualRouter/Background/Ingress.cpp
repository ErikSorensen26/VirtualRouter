#include "Ingress.h"
#include <iostream>
#include <pcap.h>
#include <mutex>

std::mutex packetQueueMutex;

Ingress::Ingress(const std::string& device, const std::string mask, const int inQueSize) : packetQueue(inQueSize) {
    char errbuf[PCAP_ERRBUF_SIZE];
    pcap_handle = pcap_open_live(device.c_str(), BUFSIZ, 1, 1000, errbuf);
    if (pcap_handle == NULL) {
        std::cerr << "Error opening device " << device << ": " << errbuf << std::endl;
        exit(1);
    }
    subnet = hexStringToNetmask(mask);
}

Ingress::~Ingress() {
    if (pcap_handle != NULL) {
        pcap_close(pcap_handle);
    }
}

void Ingress::stopSnif() {
    pcap_close(pcap_handle);
}

int Ingress::startCapture(const char* filter_exp) {
    struct bpf_program fp;
    bpf_u_int32 netmask = subnet;
    if (pcap_compile(pcap_handle, &fp, filter_exp, 0, netmask) == -1) {
        std::cerr << "Error compiling filter: " << pcap_geterr(pcap_handle) << std::endl;
        return 1;
    }
    if (pcap_setfilter(pcap_handle, &fp) == -1) {
        std::cerr << "Error setting filter: " << pcap_geterr(pcap_handle) << std::endl;
        return 1;
    }
    pcap_loop(pcap_handle, -1, packetHandler, reinterpret_cast<u_char*>(this));
    return 0;
}

void Ingress::packetHandler(u_char* user, const struct pcap_pkthdr* pkthdr, const u_char* packet) {
    Ingress* ingress = reinterpret_cast<Ingress*>(user);
    std::string packetData(reinterpret_cast<const char*>(packet), pkthdr->caplen);
    
    std::lock_guard<std::mutex> lock(packetQueueMutex);
    ingress->packetQueue.enqueue(packetData);
}

bpf_u_int32 Ingress::hexStringToNetmask(const std::string& hexString) {
    std::stringstream ss;
    ss << std::hex << hexString;
    bpf_u_int32 result;
    ss >> result;
    return result;
}
