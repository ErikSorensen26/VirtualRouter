// CommandPathIndex.cpp

#include "registry/serializer/CommandPathIndex.h"

#include "cli/session/Token.hpp"
#include "command/tree/nodes/ModeEntry.h"
#include "interface/configs/InterfaceType.hpp"
#include "registry/config/ConfigFieldResolver.hpp"

namespace config::serializer
{
void CommandPathIndex::build(const cli::tree::CommandTree& tree)
{
    table.clear();
    modedRegistries.clear();
    sourceTree = &tree;
    for (size_t m = 0; m < tree.modeCount(); ++m)
    {
        cli::tree::ModeEntry mode = tree.modeEntry(m);
        if (mode.hasRegistry())
            modedRegistries.insert(mode.registryId());

        cli::tree::Command root = mode.commands();
        walk(root, 0);
    }
}

std::vector<std::string_view> CommandPathIndex::resolverWords(uint32_t resolverNodeIndex) const
{
    std::vector<std::string_view> reversed;
    if (resolverNodeIndex == config::NO_COMMAND_INDEX || !sourceTree) return reversed;

    bool first = true;
    for (const cli::tree::Command& c : cli::tree::Command::rebind(sourceTree, resolverNodeIndex).path())
    {
        if (!first && (c.node().hasDeferred() || c.node().hasConfig() || c.node().hasTraverse())) break;
        first = false;

        std::string_view name = c.name();
        if (name.empty() || name == "<cr>") continue;
        if (cli::matchVolatilePattern(name) != cli::P_NONE) continue;
        if (interface::getInterfaceType(name) != interface::InterfaceType::UNDEFINED) continue;
        reversed.push_back(name);
    }

    return {reversed.rbegin(), reversed.rend()};
}

CommandWords CommandPathIndex::lookupKey(const CommandKey& key, std::span<const GatheredKey> gathered) const
{
    auto it = table.find(key);
    if (it == table.end()) return {};
    return buildWords(it->second, gathered);
}

void CommandPathIndex::walk(cli::tree::Command cmd, size_t depth)
{
    if (depth == 1 && cmd.name() == "show") return;

    const cli::tree::CommandNode& n = cmd.node();

    if (n.hasTraverse())
    {
        table.try_emplace(CommandKey{n.regId, NO_MEMBER, NO_MEMBER}, cmd.nodeIndex());
    }
    else if (n.hasConfig())
    {
        if (n.hasAmbiguousTuple())
        {
            const uint16_t member = n.tupleMember();
            const uint32_t nodeIndex = cmd.nodeIndex();
            config::forEachTupleField(config::RegistryEntries{}, n.ambiguousSchemaHash(),
                [&](uint16_t registry, uint16_t field)
                {
                    const uint32_t regId = cli::tree::CommandNode::packConfig(registry, field);
                    table.try_emplace(CommandKey{regId, member, NO_MEMBER}, nodeIndex);
                });
        }
        else if (n.hasEnumChange())
            table.try_emplace(CommandKey{n.regId, NO_MEMBER, n.regExt}, cmd.nodeIndex());
        else if (n.hasTuple() && n.hasTupleEnum())
            table.try_emplace(CommandKey{n.regId, n.tupleMember(), n.tupleEnumIndex()},
                               cmd.nodeIndex());
        else if (n.hasTuple())
            table.try_emplace(CommandKey{n.regId, n.tupleMember(), NO_MEMBER}, cmd.nodeIndex());
        else
            table.try_emplace(CommandKey{n.regId, NO_MEMBER, NO_MEMBER}, cmd.nodeIndex());
    }

    for (cli::tree::Command child : cmd)
        walk(child, depth + 1);
}

CommandWords CommandPathIndex::buildWords(uint32_t nodeIndex, std::span<const GatheredKey> gathered) const
{
    CommandWords out;
    out.node = cli::tree::Command::rebind(sourceTree, nodeIndex);

    std::vector<std::string_view> reversed;
    uint16_t deferredKeyFound = cli::tree::CommandNode::REGISTRY_EXT_NONE;
    size_t deferredValueAtFromLeaf = std::string_view::npos;
    for (const cli::tree::Command& c : out.node.path())
    {
        std::string_view name = c.name();
        const bool isPlaceholder = cli::matchVolatilePattern(name) != cli::P_NONE;

        if (!name.empty() && name != "<cr>" && c.node().hasDeferred())
        {
            deferredKeyFound = c.node().deferKey();
            if (isPlaceholder && deferredValueAtFromLeaf == std::string_view::npos)
                deferredValueAtFromLeaf = reversed.size();
        }

        if (name.empty() || name == "<cr>") continue;
        if (isPlaceholder) continue;
        if (interface::getInterfaceType(name) != interface::InterfaceType::UNDEFINED) continue;
        reversed.push_back(name);
    }

    out.words.assign(reversed.rbegin(), reversed.rend());
    out.deferredValueAt = deferredValueAtFromLeaf == std::string_view::npos
        ? out.words.size() : out.words.size() - deferredValueAtFromLeaf;

    if (deferredKeyFound != cli::tree::CommandNode::REGISTRY_EXT_NONE)
    {
        for (const GatheredKey& g : gathered)
        {
            if (g.deferKey != deferredKeyFound) continue;
            out.deferredClause = g.words;
            break;
        }
    }

    return out;
}
}
