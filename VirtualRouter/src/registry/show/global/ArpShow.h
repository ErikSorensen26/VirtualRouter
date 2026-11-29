/**
 * @file ArpShow.h
 * @brief The stat `show arp` hands its format (show/formats/arp.xml).
 */

#ifndef SHOW_ARP_SHOW_H
#define SHOW_ARP_SHOW_H

#include <cstdint>
#include <string>
#include <vector>

#include "interface/configs/InterfaceType.hpp"
#include "registry/show/ShowBuilder.hpp"

namespace core
{
class Global;
}

namespace show::arp
{
/// @brief One ARP entry as the `arp` format reads it.
struct ArpStat : StatBase<ArpStat>
{
    ArpStat() = default;

    std::string protocol = "Internet";
    std::string address;
    std::string hardware_addr;
    std::string type = "ARPA";
    std::string interface;
    std::string incomplete = "false"; ///< "true" or "false": the text the format's `if=` test reads.
    int32_t age_min = -1;             ///< Minutes since the entry was learned; -1 for a static or local one.
};

/// @brief Every ARP entry of every interface as a show reads it; built per command for the reason @ref show::interfaces::Stat is.
class Stat : public StatRoot<Stat, core::Global>
{
public:
    /// @brief Reads every interface's cache once: the router's own addresses first, then the learned entries; a nonzero @p only narrows it to one interface.
    explicit Stat(core::Global& global, const interface::InterfaceKey& only = {});

    /// @brief True for the show formats whose props this stat is spelled for.
    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("arp"); }

    std::vector<ArpStat> arp() const { return rows_; }

private:
    std::vector<ArpStat> rows_;
};
}

#endif // SHOW_ARP_SHOW_H
