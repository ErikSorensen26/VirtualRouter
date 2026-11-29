/**
 * @file PrefixListShow.h
 * @brief The prefix lists `show ip prefix-list` reads.
 * @ingroup SHOW_GLOBAL
 */

#ifndef SHOW_PREFIX_LIST_SHOW_H
#define SHOW_PREFIX_LIST_SHOW_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "types/IPAddress.h"
#include "registry/show/data/Stat.hpp"

namespace config
{
struct GlobalRegistry;
}

namespace show::prefixlist
{
/// @brief What an entry does with a matching prefix, printed by its label.
enum class Action : uint8_t
{
    PERMIT [[= utils::Label{"permit"}]],
    DENY [[= utils::Label{"deny"}]]
};

/// @brief One entry of a prefix list; built per fetch from the registry, so immutable.
struct EntryStat : StatBase<EntryStat>
{
    EntryStat(uint32_t sequence, Action action, types::IPPrefix prefix, uint8_t ge, uint8_t le)
        : entry_sequence(sequence), entry_action(action), entry_prefix(prefix), entry_ge(ge), entry_le(le) {}

    const uint32_t entry_sequence;
    const Action entry_action;
    const types::IPPrefix entry_prefix;
    const uint8_t entry_ge;     ///< Prefix length; 0 when the entry has no lower length bound.
    const uint8_t entry_le;     ///< Prefix length; 0 when it has no upper one.
};

/// @brief One named prefix list with its entries in sequence order.
struct ListStat : StatBase<ListStat>
{
    ListStat(std::string name, std::vector<EntryStat> entries)
        : pl_name(std::move(name)), pl_entry_count(static_cast<uint32_t>(entries.size())), pl_entries(std::move(entries)) {}

    const std::string pl_name;
    const uint32_t pl_entry_count;
    const std::vector<EntryStat> pl_entries;
};

/// @brief The IPv4 prefix lists of @p registry in name order, or only the one named by @p only when it is not null.
std::vector<ListStat> listsOf(config::GlobalRegistry& registry, const std::string* only);
}

#endif // SHOW_PREFIX_LIST_SHOW_H
