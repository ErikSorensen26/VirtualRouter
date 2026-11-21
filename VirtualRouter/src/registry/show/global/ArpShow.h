/**
 * @file ArpShow.h
 * @brief The rows `show arp` and `show ip arp` read (show/formats/arp.xml), listed by core::Global's stat.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_ARP_SHOW_H
#define SHOW_ARP_SHOW_H

#include <cstdint>

#include <IPAddress.h>
#include <Mac.h>
#include <RCU.hpp>
#include "infrastructure/Arp.h"
#include "interface/configs/InterfaceType.hpp"
#include "registry/show/ShowBuilder.hpp"

namespace show::arp
{
/// @brief The network protocol ARP resolves addresses for, printed by its label.
enum class Protocol : uint8_t { INTERNET [[= show::Label{"Internet"}]], COUNT };

/// @brief The hardware type of the addresses ARP carries, printed by its label.
enum class HardwareType : uint8_t { ARPA [[= show::Label{"ARPA"}]], COUNT };

/**
 * @brief One ARP cache entry as `show arp` reads it: a view of the entry the interface's cache holds.
 *
 * Every prop reads the live entry when a format asks, and the row stores no copy of it. The row holds no guard of its
 * own: the guard the caller holds for the whole show is what keeps the entry alive while it is read.
 */
struct Entry : StatBase<Entry>
{
public:
    /// @param entry The cache entry the row stands for; the caller's guard keeps it alive while the show reads it.
    explicit Entry(const infrastructure::Arp::ArpCacheEntry* entry) : entry(entry) {}

    const Protocol arp_protocol = Protocol::INTERNET; ///< ARP resolves IPv4 addresses only.
    types::IPv4Address arp_address() const;
    int32_t arp_age_min() const;                      ///< Minutes since the MAC was learned; -1 for a static or unresolved entry.
    types::Mac arp_hardware_addr() const;
    bool arp_incomplete() const;                      ///< True until the entry resolves; the format prints "Incomplete" for it.
    const HardwareType arp_type = HardwareType::ARPA; ///< Ethernet hardware.
    interface::InterfaceKey arp_interface() const;

private:
    const infrastructure::Arp::ArpCacheEntry* const entry;
};
}

#endif // SHOW_ARP_SHOW_H
