// CommandTree.cpp

#include "CommandTree.h"
#include "command/Compiler.hpp"
#include <Json.hpp>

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

uint32_t CommandTree::childIndex(const CommandNode& parent, uint32_t ordinal) const
{
    if (ordinal >= parent.subcmdSiz)
        throw std::runtime_error("cli::tree::CommandTree: subcommand index out of range");
    return parent.subcmdOff + ordinal;
}
}
