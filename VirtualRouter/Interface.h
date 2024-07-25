#pragma once

#include "Background/Ingress.h"
#include "Background/Egress.h"
#include "Background/Process.h"
#include "Functions.h"

#include <map>
#include <thread>
#include <iostream>
#include <chrono>
#include <mutex>
#include <memory>

using namespace std;

struct ipInfo {
    string ip = "";
    string subnet = "";
    string mac = "";
    unsigned long speed;
};

class Interface {
public:
    Functions* function = Functions::getInstance();

    Interface(string outInterface, const int inQueSiz, const int outQueSiz);
    ~Interface();
    
    void setIPv4(string& ip, string& subnet);

    char id;
    unsigned long bandwidth;
    string ipAddress  = "";
    string macAddress = "";
    string mask = "";

    uint16_t mtu = 1500;
    bool shutdown = true;
    void Shutdown(bool shut);

    void startThreads();
    void stopThreads();

    ipInfo Get();

    string outInt;

    RingBuffer<std::string> packetOutQueue;

    string vrf = "default";
private:
    Ingress packetCapture;
    Egress packetSend;

    std::mutex packetInQueueMutex;
    std::mutex packetOutQueueMutex;
    std::mutex threadsRunningMutex;

    void PacketIngress(Ingress& packetCapture);
    void PacketEgress(Egress& packetSend);
    void Process(Ingress& packetCapture);

    std::thread thread1;
    std::thread thread2;
    std::thread thread3;
    bool threadsRunning = false;

    int inQsiz;
    int outQsiz;
};

extern Interface* CurrentInterface;
extern map<int, std::shared_ptr<Interface>> DialerList;
extern map<int, std::shared_ptr<Interface>> GigabitList;
extern map<int, std::shared_ptr<Interface>> FastEthernetList;
extern map<int, std::shared_ptr<Interface>> EthernetList;
extern map<int, std::shared_ptr<Interface>> LoopbackList;
extern map<int, std::shared_ptr<Interface>> PortchannelList;
extern map<int, std::shared_ptr<Interface>> TunnelList;
extern map<int, std::shared_ptr<Interface>> VirtualTemplateList;
extern map<int, std::shared_ptr<Interface>> VlanList;
