/**
 * @file GlobalShow.h
 * @brief Global's stat: what the router-wide shows read, from `show version` to `show ip route`.
 * @ingroup SHOW_GLOBAL
 *
 * @defgroup SHOW_GLOBAL Show Stats
 * @ingroup SHOW
 * @brief The stats show formats read: Global's own and each protocol's.
 */

#ifndef SHOW_GLOBAL_SHOW_H
#define SHOW_GLOBAL_SHOW_H

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "types/IPAddress.h"
#include "registry/show/data/ShowSource.hpp"
#include "registry/show/data/Stat.hpp"
#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/interface/InterfaceRegistry.h"
#include "core/routing/rib/RibEntry.hpp"
#include "interface/Interface.h"
#include "registry/show/stats/arp/ArpShow.h"
#include "registry/show/stats/global/ProtocolsShow.h"
#include "registry/show/stats/route/RouteShow.h"
#include "registry/show/stats/dhcp/DhcpShow.h"
#include "registry/show/stats/prefixlist/PrefixListShow.h"
#include "registry/show/stats/runningconfig/RunningConfigShow.h"
#include "registry/show/stats/vrf/VrfShow.h"

namespace show::global
{
/// @brief The day of the week, printed by its label.
enum class Weekday : uint8_t
{
    SUN [[= utils::Label{"Sun"}]],
    MON [[= utils::Label{"Mon"}]],
    TUE [[= utils::Label{"Tue"}]],
    WED [[= utils::Label{"Wed"}]],
    THU [[= utils::Label{"Thu"}]],
    FRI [[= utils::Label{"Fri"}]],
    SAT [[= utils::Label{"Sat"}]]
};

/// @brief The month, printed by its label.
enum class Month : uint8_t
{
    JAN [[= utils::Label{"Jan"}]],
    FEB [[= utils::Label{"Feb"}]],
    MAR [[= utils::Label{"Mar"}]],
    APR [[= utils::Label{"Apr"}]],
    MAY [[= utils::Label{"May"}]],
    JUN [[= utils::Label{"Jun"}]],
    JUL [[= utils::Label{"Jul"}]],
    AUG [[= utils::Label{"Aug"}]],
    SEP [[= utils::Label{"Sep"}]],
    OCT [[= utils::Label{"Oct"}]],
    NOV [[= utils::Label{"Nov"}]],
    DEC [[= utils::Label{"Dec"}]]
};

/// @brief One kernel interface type and the ports the hardware manager found for it.
struct PortStat : StatBase<PortStat>
{
    PortStat(std::string name, uint32_t count) : port_name(std::move(name)), port_count(count) {}

    const std::string port_name; ///< The interface type's CLI word, e.g. "GigabitEthernet"; the enumerator names are not the CLI words.
    const uint32_t port_count;   ///< Ports of that type that exist.
};

/// @brief One installed software package, with the names show/formats/version.xml spells.
struct PackageStat : StatBase<PackageStat>
{
    PackageStat(std::string name, std::string version, std::string status, bool active, std::string role, std::string file,
                std::string location, std::string built, std::string file_sha1_checksum)
        : name(std::move(name)), version(std::move(version)), status(std::move(status)), active(active), role(std::move(role)),
          file(std::move(file)), location(std::move(location)), built(std::move(built)),
          file_sha1_checksum(std::move(file_sha1_checksum)) {}

    const std::string name;
    const std::string version;
    const std::string status;
    const bool active;          ///< True for the package that is running.
    const std::string role;
    const std::string file;     ///< The executable this package is.
    const std::string location; ///< The host it runs on.
    const std::string built;
    const std::string file_sha1_checksum;
};

/**
 * @brief The router as the router-wide shows read it: Global's stat, found in the global registry's scope.
 *
 * Global owns it the way an EIGRP process owns its stat. The interfaces are listed through the interface registries,
 * each interface's own stat a row; ARP entries are read live from the interface caches; VRFs are borrowed from the
 * routing instances, and the rest is computed from the live router when a format asks. Every borrowed entry stays alive
 * under the guard the caller holds for the whole show. Each list's props carry a prefix of their own, since a prop name
 * is resolved across every list of the stat.
 */
class Global : public StatRoot<Global, config::GlobalRegistry>, public ::show::ShowSource
{
public:
    /// @brief The show context over this stat.
    ::show::ShowContext showContext() override;

    /// @brief A stat over the global registry @p reg, whose context is the Global it reads.
    explicit Global(config::GlobalRegistry& reg) : StatRoot(reg) {}

    // VERSION

    /// @brief The software this process is: the router has one package, itself.
    std::vector<PackageStat> packages() const;

    StatView<&config::GlobalRegistry::HOSTNAME> hostname;
    std::string hardware() const;            ///< What the hardware manager reports, in words.
    uint32_t port_total() const;             ///< Every port, of every type.
    std::vector<PortStat> port_type() const; ///< One item per interface type, sorted by type.

    // CLOCK

    uint32_t time() const;                   ///< Seconds into the day, which the format's duration reads.
    const std::string timezone = "UTC";      ///< The clock always runs in UTC.
    Weekday weekday() const;
    Month month() const;
    uint32_t day() const;                    ///< Day of the month, from 1.
    uint32_t year() const;
    const bool synchronized = false;         ///< The router has no time source, so its clock is never authoritative.

    // INTERFACES

    /// @brief Every interface, in registry order; only the one named when a name is given. Borrowed from the interfaces' own stats.
    StatRefs<::show::interfaces::Interface> interfaces(const std::string* interfaceName) const;

    /// @brief Every ARP entry of every interface, sorted by address; only the named interface's when a name is given. Rows are built per fetch from the caches.
    std::vector<::show::arp::Entry> arp(const std::string* interfaceName) const;

    // VRFS

    /// @brief Every VRF that has a routing instance, the default first, the rest by name; borrowed from the instances.
    StatRefs<vrf::Vrf> vrfs() const;

    // PROTOCOLS

    /// @brief One row per routing protocol process of the router, as each protocol's own stat reports it: OSPF in every VRF, then OSPFv3, BGP and EIGRP.
    std::vector<ProtocolStat> protocols() const;

    // ROUTES

    std::optional<types::IPAddress> gateway() const; ///< The next hop of 0.0.0.0/0; unset when the table has no default route.
    const types::IPv4Address gateway_network{}; ///< The default route's network, 0.0.0.0; printed only beside a gateway.

    /// @brief The default VRF's best IPv4 routes, grouped by classful network, each group sorted by prefix.
    /// With an address, only the route a packet to it would take: the longest prefix that holds it.
    std::vector<route::NetworkStat> networks(const types::IPv4Address* address) const;

    /// @brief The default VRF's best IPv6 routes, sorted by prefix.
    std::vector<route6::RouteStat> routes() const;

    // ROUTE SUMMARY

    const std::string table_name = "default"; ///< Global's route shows read only the default VRF's table.
    const uint32_t table_id = 0;
    const uint32_t maximum_paths = MAX_NEXTHOP; ///< Equal-cost next hops a RIB entry can hold; fixed at compile time.
    std::vector<routesummary::SourceStat> sources() const; ///< One row per source and process that installed routes.
    uint32_t total_networks() const;
    uint32_t total_subnets() const;
    const uint32_t total_replicates = 0;     ///< The RIB keeps no replicated routes.
    const uint32_t total_overhead = 0;       ///< Bytes; the RIB does not account overhead apart from the routes.
    uint64_t total_memory() const;

    // PREFIX LISTS

    std::vector<prefixlist::ListStat> prefix_lists(const std::string* only) const; ///< Every IPv4 prefix list, sorted by name; only the one named when a name is given.

    // CONFIGURATION

    std::vector<runningconfig::RunningLine> running_config(const std::string* interfaceName) const; ///< Every line of the running configuration; only the named interface's block when a name is given.
    std::vector<runningconfig::StartupLine> startup_config() const; ///< Every line of the saved configuration.
    bool startup_absent() const;             ///< True when nothing was saved: no file, or the `{}` placeholder.
};
}

#endif // SHOW_GLOBAL_SHOW_H
