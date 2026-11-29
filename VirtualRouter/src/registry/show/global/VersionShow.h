/**
 * @file VersionShow.h
 * @brief The stat `show version` hands its format (show/formats/version.xml).
 */

#ifndef SHOW_VERSION_SHOW_H
#define SHOW_VERSION_SHOW_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "registry/show/ShowBuilder.hpp"

namespace core
{
class Global;
}

namespace show::version
{
/// @brief One kernel interface type and the ports the hardware manager found for it.
struct PortStat : StatBase<PortStat>
{
    PortStat() = default;
    PortStat(std::string name, uint32_t count) : port_name(std::move(name)), port_count(count) {}

    std::string port_name;   ///< The interface type, e.g. "GigabitEthernet".
    uint32_t port_count = 0; ///< Ports of that type that exist.
};

/// @brief One installed software package, with the names show/formats/version.xml spells.
struct PackageStat : StatBase<PackageStat>
{
    PackageStat() = default;

    std::string name;
    std::string version;
    std::string status;
    std::string active;   ///< "true" or "false": the text the format's `if="${active}"` test reads.
    std::string role;
    std::string file;     ///< The executable this package is.
    std::string location; ///< The host it runs on.
    std::string built;
    std::string file_sha1_checksum;
};

/**
 * @brief The router's own identity as a show may read it.
 *
 * Everything is computed at fetch time from the live Global, so the stat holds no copy of anything. Global is not a
 * config registry, but it plays the same role to this stat that one plays to a protocol's: the object the stat reads
 * through. No member names a Traverse, so the registry type is only ever used as a reference.
 */
class Stat : public StatRoot<Stat, core::Global>
{
public:
    explicit Stat(core::Global& global) : StatRoot(global) {}

    /// @brief True for the show formats whose props this stat is spelled for.
    static constexpr bool serves(uint32_t h) { return h == ::utils::tokenHash("version"); }

    /// @brief The software this process is: the router has one package, itself.
    std::vector<PackageStat> packages() const;

    std::string hostname() const;
    std::string hardware() const;           ///< What the hardware manager reports, in words.
    uint32_t port_total() const;            ///< Every port, of every type.
    std::vector<PortStat> port_type() const; ///< One item per interface type, sorted by type.
};
}

#endif // SHOW_VERSION_SHOW_H
