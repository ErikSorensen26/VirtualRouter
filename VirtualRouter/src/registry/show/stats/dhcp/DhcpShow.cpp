// DhcpShow.cpp

#include "registry/show/stats/dhcp/DhcpShow.h"

#include <algorithm>
#include <ctime>
#include <mutex>

#include "services/dhcp/dhcpv4/DhcpServer.h"
#include "services/dhcp/dhcpv4/IPv4LeaseManager.h"

namespace show::dhcp
{
std::vector<BindingStat> Stat::bindings() const
{
    // The server's scopes are read now, under its lock; with no server, the lease stores this stat was given.
    std::vector<const services::dhcp::IPv4LeaseManager*> stores = scopes;
    if (server)
    {
        stores.clear();
        std::lock_guard<std::mutex> lock(server->serverMutex);
        for (const auto& [name, network] : server->networks)
            if (network && network->leaseManager) stores.push_back(network->leaseManager);
    }

    // Collected and sorted by address before the rows are built, as a row's fields are const.
    struct Lease { types::IPv4Address address; std::string clientId; std::string ends; };
    std::vector<Lease> leases;
    const std::time_t now = std::time(nullptr);
    for (const services::dhcp::IPv4LeaseManager* store : stores)
    {
        for (const auto& lease : store->snapshot())
        {
            const std::time_t ends = now + lease.secondsLeft;
            std::tm parts{};
            gmtime_r(&ends, &parts);
            char buf[32];
            std::strftime(buf, sizeof(buf), "%b %d %Y %I:%M %p", &parts);
            leases.push_back({types::IPv4Address(lease.ip), lease.clientId, buf});
        }
    }
    std::ranges::sort(leases, [](const Lease& a, const Lease& b) { return a.address.addr < b.address.addr; });

    std::vector<BindingStat> rows;
    rows.reserve(leases.size());
    for (Lease& l : leases) rows.emplace_back(l.address, std::move(l.clientId), std::move(l.ends));
    return rows;
}
}
