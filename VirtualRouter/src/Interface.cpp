#include <Interface.h>
#include <iostream>
#include <thread>
#include <chrono>
#include <mutex>
#include <map>
#include <memory>
#include <string>

using namespace std;

Interface::Interface(string outInterface, const int inQueSiz, const int outQueSiz) : packetCapture(outInterface, "FF000000", inQueSiz), packetSend(outInterface), threadsRunning(false), packetOutQueue(outQueSiz) {
    outInt = outInterface;
    inQsiz = inQueSiz;
    outQsiz = outQueSiz;
    startThreads();
}

void Interface::setIPv4(string& ip, string& subnet) {
    {
        std::lock_guard<std::mutex> lock(threadsRunningMutex);
        ipAddress = ip;
        mask = subnet;
        cout << outInt << endl;
        string sub = function->maskToHex(subnet);
    }
}

ipInfo Interface::Get() {
    ipInfo info;
    info.ip = ipAddress;
    info.subnet = mask;
    info.mac = macAddress;
    info.speed = bandwidth;
    return info;
}

void Interface::startThreads() {

    threadsRunning = true;

    std::lock_guard<std::mutex> lock(threadsRunningMutex);
    thread1 = std::thread(&Interface::PacketIngress, this, std::ref(packetCapture));
    thread2 = std::thread(&Interface::PacketEgress, this, std::ref(packetSend));
    thread3 = std::thread(&Interface::Process, this, std::ref(packetCapture));
}

void Interface::PacketIngress(Ingress& packetCapture) {
    while (threadsRunning) {
        if (packetCapture.startCapture(NULL) != 0) { 
            std::cerr << "Error starting packet capture." << std::endl;
            std::this_thread::sleep_for(std::chrono::seconds(1));
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
}

void Interface::PacketEgress(Egress& packetSend) {
    std::lock_guard<std::mutex> lock(packetOutQueueMutex);
    while (threadsRunning) {
        {
            if (!packetOutQueue.isEmpty()) {
                std::string packet = packetOutQueue.dequeue();
                packetSend.sendPacket(packet);
            }
        }
        std::this_thread::sleep_for(std::chrono::microseconds(1));
    }
}

void Interface::Process(Ingress& packetCapture) {
    std::lock_guard<std::mutex> lock(packetInQueueMutex);
    while (threadsRunning) {
        {
            if (!packetCapture.packetQueue.isEmpty()) {
                std::string packet = packetCapture.packetQueue.dequeue();
                Packet p(packet);
                //cout << function->getIPAddress(p.ipv4.destinationAddress) << endl;
                p.Decapsulate();
                PacketInfo PacketInformation = p.packetInfo;
                ProcessPacket process(PacketInformation, vrf, shutdown);
                Encapsulate encap; packet = encap.Process(PacketInformation, p.afterPacket);

                cout << packet;
            }
        }
        std::this_thread::sleep_for(std::chrono::microseconds(1));
    }
}

void Interface::stopThreads() {
    {
        std::lock_guard<std::mutex> lock(threadsRunningMutex);
        threadsRunning = false;
    }
    if (thread1.joinable()) thread1.detach();
    if (thread2.joinable()) thread2.join();
    if (thread3.joinable()) thread3.join();
    cout << "stopped";
}

void Interface::Shutdown(bool shut) {
    if (shut) {
        threadsRunning = false;
        shutdown = true;
    } else if (!shut) {
        threadsRunning = true;
        shutdown = false;
    }
}

Interface::~Interface() {
    stopThreads();
}

// Initialize the shared pointer
Interface* CurrentInterface = NULL;

map<int, std::shared_ptr<Interface>> DialerList;
map<int, std::shared_ptr<Interface>> GigabitList;
map<int, std::shared_ptr<Interface>> FastEthernetList;
map<int, std::shared_ptr<Interface>> EthernetList;
map<int, std::shared_ptr<Interface>> LoopbackList;
map<int, std::shared_ptr<Interface>> PortchannelList;
map<int, std::shared_ptr<Interface>> TunnelList;
map<int, std::shared_ptr<Interface>> VirtualTemplateList;
map<int, std::shared_ptr<Interface>> VlanList;
