// CommandTree.cpp

#include "CommandTree.h"
#include "command/Compiler.h"
#include <algorithm>
#include "utils/text/Json.hpp"

namespace cli::tree
{
CommandTree::CommandTree(std::vector<std::byte> builtBuffer)
    : owned(command::Storage(std::move(builtBuffer))), compiled(&owned)
{
    bindBase();
}

CommandTree::CommandTree(const command::Image& image)
    : compiled(&image)
{
    bindBase();
}

CommandTree::CommandTree(const std::string& sourcePath, const std::string& binaryPath)
    : owned(command::load({sourcePath, {}}, binaryPath)), compiled(&owned)
{
    bindBase();
}

CommandTree::CommandTree(CommandTree&& other) noexcept
{
    *this = std::move(other);
}

CommandTree& CommandTree::operator=(CommandTree&& other) noexcept
{
    if (this == &other) return *this;

    // The spans point into the image's bytes, which a move does not relocate.
    const bool ownsImage = other.compiled == &other.owned;
    owned = std::move(other.owned);
    compiled = ownsImage ? &owned : other.compiled;
    patch = std::move(other.patch);
    baseModes = other.baseModes;
    baseNodes = other.baseNodes;
    modeBase = std::move(other.modeBase);

    other.compiled = nullptr;
    other.baseModes = {};
    other.baseNodes = {};
    return *this;
}

uint32_t CommandTree::grammarHash() const
{
    return compiled && compiled->valid() ? compiled->fileHeader()->grammarHash : 0;
}

PortCounts CommandTree::readPortCounts(const std::string& hwConfigPath)
{
    PortCounts counts;
    try
    {
        ::utils::json::JsonNode dom = ::utils::json::load(hwConfigPath);
        if (!dom.isObject() || !dom.contains("Interface")) return counts;

        ::utils::json::JsonNode interfaces = dom["Interface"];
        if (!interfaces.isObject()) return counts;

        for (const auto& entry : interfaces)
            if (entry.isArray())
                counts.emplace(entry.name, entry.children.size());
    }
    catch (const std::exception&)
    {
        counts.clear();
    }
    return counts;
}

void CommandTree::applyPortCounts(const PortCounts& counts)
{
    if (counts.empty()) return;

    for (uint32_t parentIdx = 0; parentIdx < baseNodes.size(); ++parentIdx)
    {
        const CommandNode& parent = baseNodes[parentIdx];
        if (parent.subcmdSiz == 0 || parent.nameId == CommandNode::STR_NONE) continue;

        auto it = counts.find(std::string(strText(parent.nameId)));
        if (it == counts.end() || it->second == 0) continue;

        for (uint32_t ord = 0; ord < parent.subcmdSiz; ++ord)
        {
            const uint32_t childIdx = parent.subcmdOff + ord;
            if (childIdx >= baseNodes.size()) break;

            const CommandNode& child = baseNodes[childIdx];
            if (child.nameId == CommandNode::STR_NONE) continue;

            const std::string range = expandPortPlaceholder(strText(child.nameId), it->second);
            if (range.empty()) continue;

            patch.patchName(childIdx, child, range);
        }
    }
}

void CommandTree::build(const std::string& sourcePath, const std::string& binaryPath)
{
    command::build({sourcePath, {}}, binaryPath);
}

void CommandTree::bindBase()
{
    if (!compiled || !compiled->valid())
        throw std::runtime_error("cli::tree::CommandTree: no compiled binary to bind");

    baseModes = compiled->modes();
    baseNodes = compiled->nodes();

    // Each mode's subtree is numbered right after the previous one's.
    modeBase.clear();
    modeBase.reserve(baseModes.size());
    uint32_t next = 0;
    for (const ModeEntryNode& m : baseModes)
    {
        if (m.cmdOff >= baseNodes.size())
            throw std::runtime_error("cli::tree::CommandTree: mode root out of range");

        modeBase.push_back(next);
        next += baseNodes[m.cmdOff].expanded;
    }
}

ModeEntry CommandTree::getMode(CliMode mode) const
{
    cli::ModePath path = cli::getPath(mode);
    size_t index;
    if (path.size() == 1)
        index = findMode(path[0]);
    else if (path.size() == 2)
        index = findMode(path[0], path[1]);
    else
        throw std::runtime_error("cli::tree::CommandTree: submode goes too deep");

    if (index >= baseModes.size())
        throw std::runtime_error("cli::tree::CommandTree: mode index out of range");

    return ModeEntry(this, static_cast<uint32_t>(index));
}

ModeEntry CommandTree::modeEntry(size_t index) const
{
    if (index >= baseModes.size())
        throw std::runtime_error("cli::tree::CommandTree: mode index out of range");

    return ModeEntry(this, static_cast<uint32_t>(index));
}

size_t CommandTree::modeCount() const
{
    return baseModes.size();
}

size_t CommandTree::findMode(const std::string_view modeName) const
{
    return findMode(modeName, {});
}

size_t CommandTree::findMode(const std::string_view modeName, std::string_view subName) const
{
    for (size_t i = 0; i < baseModes.size(); ++i)
    {
        ModeEntry e(this, static_cast<uint32_t>(i));
        if (e.name() == modeName && e.subName() == subName) return i;
    }
    return NPOS;
}

const ModeEntryNode& CommandTree::modeAt(uint32_t idx) const
{
    if (idx >= baseModes.size())
        throw std::runtime_error("cli::tree::CommandTree: mode index out of range");
    return baseModes[idx];
}

std::string_view CommandTree::strText(uint16_t id) const
{
    if (id == CommandNode::STR_NONE) return {};
    if (id >= TreePatch::ID_BIAS) return patch.text(id);

    // The image checked every entry against the blob when it was opened.
    return compiled->str(id);
}

const CommandNode& CommandTree::nodeAt(uint32_t idx) const
{
    if (idx >= baseNodes.size())
        throw std::runtime_error("cli::tree::CommandTree: node index out of range");

    if (!patch.empty())
        if (const CommandNode* patched = patch.find(idx)) return *patched;

    return baseNodes[idx];
}

template <class Visit>
bool CommandTree::descend(uint32_t virt, Visit&& visit) const
{
    // The last mode whose root starts at or before virt owns it.
    const auto owner = std::upper_bound(modeBase.begin(), modeBase.end(), virt);
    if (owner == modeBase.begin()) return false;

    const size_t mode = static_cast<size_t>(owner - modeBase.begin()) - 1;
    uint32_t phys = baseModes[mode].cmdOff;
    uint32_t at = modeBase[mode];
    if (virt - at >= baseNodes[phys].expanded) return false;

    visit(Command(this, at, phys));
    while (at != virt)
    {
        const CommandNode& n = baseNodes[phys];
        uint32_t childVirt = at + 1;
        bool found = false;
        for (uint32_t k = 0; k < n.subcmdSiz; ++k)
        {
            const uint32_t child = n.subcmdOff + k;
            if (child >= baseNodes.size()) return false;

            // virt is at or past childVirt here: it starts past the node and only moves on after skipping a whole sibling.
            const uint32_t span = baseNodes[child].expanded;
            if (virt - childVirt < span)
            {
                phys = child;
                at = childVirt;
                found = true;
                break;
            }
            childVirt += span;
        }
        if (!found) return false;
        visit(Command(this, at, phys));
    }
    return true;
}

Command CommandTree::locate(uint32_t virt) const
{
    Command found;
    descend(virt, [&](const Command& c) { found = c; });
    return found;
}

std::vector<Command> CommandTree::pathTo(uint32_t virt) const
{
    std::vector<Command> chain;
    if (!descend(virt, [&](const Command& c) { chain.push_back(c); })) return {};

    std::reverse(chain.begin(), chain.end());
    return chain;
}

size_t CommandTree::depthOf(uint32_t virt) const
{
    size_t depth = 0;
    if (!descend(virt, [&](const Command&) { ++depth; })) return 0;
    return depth;
}

uint32_t CommandTree::childIndex(const CommandNode& parent, uint32_t ordinal) const
{
    if (ordinal >= parent.subcmdSiz)
        throw std::runtime_error("cli::tree::CommandTree: subcommand index out of range");
    return parent.subcmdOff + ordinal;
}
}
