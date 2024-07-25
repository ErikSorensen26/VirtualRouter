#include "RoutingTable.h"

//cpu {cef punted {routing table {prot, network, prefix, next hop, out int}, arp {ip, mac}, ip input, input {static, connected, ospf}} cef switched {fib {network, prefix, adjacency}, ad table {ip next hop mac, interface, egress mac}}}
// fib is checked {yes {pair adjacency entry} no {glean, go to cpu}}
RoutingTable::RoutingTable() {

}

void RoutingTable::addEntry(
    const string& vrf,
    const string& protocol, const string& network,
    const string& prefix, const string& nextHop,
    const string& interface, const string& mac
    ) {
    RoutingEntry entry;

    entry.rib.interface = interface;
    entry.rib.network = network;
    entry.rib.nextHop = nextHop;
    entry.rib.prefix = prefix;
    entry.rib.protocol = protocol;

    entry.arp.ipAddress = nextHop;
    entry.arp.mac = mac;

    entry.fib.adjacency = nextHop;
    entry.fib.network = network;
    entry.fib.prefix = prefix;

    entry.adj.interface = interface;
    entry.adj.ipAddress = nextHop;
    entry.adj.mac = mac;

    //routingTable[vrf].push_back(entry);
}