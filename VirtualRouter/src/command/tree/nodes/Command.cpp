// Command.cpp

#include "Command.h"
#include "../CommandTree.h"

constexpr std::string_view CARRIAGE_RETURN = "<cr>";

namespace cli::tree
{
Command::Command(const CommandTree* tree, uint32_t index, uint32_t physical)
    : tree(tree), index(index), physical(physical)
{}

Command Command::rebind(const CommandTree* tr, uint32_t idx)
{
    return tr ? tr->locate(idx) : Command{};
}

bool Command::hasProp(CommandNode::Property prop) const
{
    if (!tree) return false;
    return resolveNode().has(prop);
}

bool Command::hasExclusiveCR() const
{
    return hasCarriageReturn() && size() == 1;
}

bool Command::hasCarriageReturn() const
{
    if (size() == 0) return true;
    return find(CARRIAGE_RETURN) != NPOS;
}

std::string_view Command::name() const
{
    if (!tree) return CARRIAGE_RETURN;
    return tree->strText(resolveNode().nameId);
}

std::string_view Command::desc() const
{
    if (!tree) return {};
    return tree->strText(resolveNode().descId);
}

uint32_t Command::enumIdx() const
{
    if (!tree) return {};
    const CommandNode& n = resolveNode();
    return n.hasEnumChange()
        ? n.regExt : tree::CommandNode::REGISTRY_EXT_NONE;
}

std::string_view Command::recurseExcludeCsv() const
{
    if (!tree) return {};
    return tree->strText(resolveNode().recurseExcludeId);
}

size_t Command::size() const
{
    if (!tree) return 0;
    const CommandNode& n = resolveNode();
    return n.subcmdSiz;
}

uint32_t Command::childPhysical(uint32_t ordinal) const
{
    return tree->childIndex(resolveNode(), ordinal);
}

uint32_t Command::childExpanded(uint32_t ordinal) const
{
    return tree->nodeAt(childPhysical(ordinal)).expanded;
}

Command Command::at(size_t i) const
{
    if (!tree) return {};

    // A child's index sits after the whole subtree of every sibling before it.
    uint32_t virt = index + 1;
    for (uint32_t j = 0; j < i; ++j)
        virt += childExpanded(j);

    return Command(tree, virt, childPhysical(static_cast<uint32_t>(i)));
}

std::vector<Command> Command::path() const
{
    if (!tree) return {};
    return tree->pathTo(index);
}

std::vector<Command> Command::ancestors() const
{
    std::vector<Command> chain = path();
    if (!chain.empty()) chain.erase(chain.begin());
    return chain;
}

size_t Command::depth() const
{
    return tree ? tree->depthOf(index) : 0;
}

size_t Command::find(std::string_view childName) const
{
    if (!tree) return NPOS;
    size_t count = size();
    for (size_t i = 0; i < count; ++i)
        if (tree->strText(tree->nodeAt(childPhysical(static_cast<uint32_t>(i))).nameId) == childName) return i;
    return NPOS;
}

const CommandNode& Command::resolveNode() const
{
    return tree->nodeAt(physical);
}

Command Command::Iterator::operator*() const
{
    return Command(parent->tree, virt, parent->childPhysical(i));
}

Command::Iterator& Command::Iterator::operator++()
{
    virt += parent->childExpanded(i);
    ++i;
    return *this;
}
}
