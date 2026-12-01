/**
 * @file IPv4LeaseManager.h
 * @ingroup SERVICES_DHCP_V4
 */

// LeaseManager.h

#ifndef IPV4_LEASE_MANAGER_H
#define IPV4_LEASE_MANAGER_H

#include <vector>
#include <string>
#include <unordered_map>
#include <mutex>
#include <chrono>
#include "IPv4Pool.h"
#include "TimeManager.h"

namespace services::dhcp
{
struct Configs;

class IPv4LeaseManager
{
public:
    explicit IPv4LeaseManager(IPv4Pool& pool, Configs& configs);

    bool createLeaseFromTemp(const ClientID& clientId, uint32_t tempIp, uint32_t leaseTime, uint32_t t1, uint32_t t2);
    uint32_t createLease(const ClientID& clientId, uint32_t leaseTime, uint32_t t1, uint32_t t2);
    bool createLeaseFromReq(const ClientID& clientId, uint32_t reqIp, uint32_t leaseTime, uint32_t t1, uint32_t t2);
    bool renewLease(const ClientID& clientId, uint32_t leaseTime, uint32_t t1, uint32_t t2);
    bool rebindLease(const ClientID& clientId, uint32_t ip, uint32_t leaseTime, uint32_t t1, uint32_t t2);
    bool releaseLease(const ClientID& clientId);
    bool declineLease(const ClientID& clientId, uint32_t ip);
    size_t size();
    
    bool hasLease(const ClientID& clientId, uint32_t ip) const;
    uint32_t getIP(const ClientID& clientId) const;
    bool match(const ClientID& clientId, uint32_t ip) const;

    struct Lease
    {
        uint32_t ip;
        uint32_t leaseTime;
        uint32_t t1;
        uint32_t t2;
        std::chrono::steady_clock::time_point expiry;
        uint32_t timerId;
    };

    std::optional<Lease> getLease(const ClientID& clientId, uint32_t ip) const;

    /// @brief One lease as a show reads it.
    struct LeaseView
    {
        uint32_t ip = 0;
        std::string clientId;       ///< The client identifier as hex bytes.
        int64_t secondsLeft = 0;    ///< Until the lease expires; zero once it has.
    };

    /// @brief Copies the leases out under the lease lock.
    std::vector<LeaseView> snapshot() const;

private:

    mutable std::mutex leaseMutex;
    std::unordered_map<ClientID, Lease> leases;
    IPv4Pool& pool;
    core::TimeManager& timeManager;
    Configs& configs;

    void expireLease(const ClientID& clientId);

    /// @brief Timer callback: expires the lease holding timer @p timerId, if one still does.
    void leaseTimerExpired(uint32_t timerId);
};
} // namespace services::dhcp

#endif // IPV4_LEASE_MANAGER_H

