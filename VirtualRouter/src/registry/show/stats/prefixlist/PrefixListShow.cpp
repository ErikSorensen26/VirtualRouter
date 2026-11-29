// PrefixListShow.cpp

#include "registry/show/stats/prefixlist/PrefixListShow.h"

#include <algorithm>
#include <tuple>

#include "registry/config/global/GlobalRegistry.h"
#include "registry/config/policy/PrefixListRegistry.h"

namespace show::prefixlist
{
std::vector<ListStat> listsOf(config::GlobalRegistry& registry, const std::string* only)
{
    using List = config::PrefixListRegistry<types::IPv4Prefix>;

    std::vector<std::pair<std::string, std::vector<EntryStat>>> lists;
    for (const auto& [name, list] : registry.get<&config::GlobalRegistry::IP_PREFIX_LIST>().get())
    {
        if (!list || (only && name != *only)) continue;

        // Collected and sorted by sequence before the rows are built, as a row's fields are const.
        struct Raw { uint32_t sequence; Action action; types::IPPrefix prefix; uint8_t ge; uint8_t le; };
        std::vector<Raw> raw;
        const auto collect = [&](Action action, const auto& field) {
            field.readEach([&](const auto& entry) {
                raw.push_back({std::get<0>(entry), action, types::IPPrefix(std::get<1>(entry).value), std::get<2>(entry).value, std::get<3>(entry).value});
            });
        };
        collect(Action::PERMIT, list->template get<&List::PERMIT>());
        collect(Action::DENY, list->template get<&List::DENY>());
        std::ranges::sort(raw, {}, &Raw::sequence);

        std::vector<EntryStat> entries;
        entries.reserve(raw.size());
        for (const Raw& r : raw) entries.emplace_back(r.sequence, r.action, r.prefix, r.ge, r.le);
        lists.emplace_back(name, std::move(entries));
    }

    // Sorted by name before the rows are built, as a row's fields are const.
    std::ranges::sort(lists, {}, &std::pair<std::string, std::vector<EntryStat>>::first);
    std::vector<ListStat> rows;
    rows.reserve(lists.size());
    for (auto& [name, entries] : lists) rows.emplace_back(name, std::move(entries));
    return rows;
}
}
