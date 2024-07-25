#pragma once

#include <vector>
#include <fstream>
#include <string>
#include <any>
#include <map>

#include "../Functions.h"

using namespace std;

//struct macTable {
//    string macAddress, type, port;
//}
//struct interfaceTable {
//    string port, name, status, duplex, speed, type;
//}
struct RoutingEntry {

    // control

    struct Rib {
        string protocol;
        string network;
        string prefix;
        string nextHop;
        string interface;
    } rib;

    struct Arp {
        string ipAddress;
        string mac;
    } arp;
    
    struct Input {
        string stat;
        string connected;
        string ospf;
    } input;

    // data

    struct Fib {
        string network;
        string prefix;
        string adjacency;
    } fib;

    struct AdjTable {
        string ipAddress;
        string mac;
        string interface;
    } adj;
};

class RoutingTable {
public:
    RoutingTable();
    void checkFib();
    void addEntry(const string& vrf, const string& protocol, const string& network, const string& prefix, const string& nextHop, const string& interface, const string& mac);

    static map<string, vector<RoutingEntry>> routingTable;
private:
};