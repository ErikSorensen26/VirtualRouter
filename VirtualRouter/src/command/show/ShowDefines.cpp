// ShowDefines.cpp

#include "ShowDefines.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace show::compiler
{
namespace
{
constexpr std::string_view DEFINE_TAG = "define";
constexpr std::string_view USE_TAG = "use";

std::string_view attributeOf(const Source& e, std::string_view name)
{
    for (const auto& [key, value] : e.attributes)
        if (key == name) return value;
    return {};
}

[[noreturn]] void failAt(const std::string& file, const Source& at, const std::string& msg)
{
    throw std::runtime_error("show::compiler: '" + file + "': <" + at.element + ">: " + msg);
}
}

bool isNcName(std::string_view v)
{
    if (v.empty()) return false;
    const unsigned char first = static_cast<unsigned char>(v.front());
    if (!std::isalpha(first) && first != '_') return false;
    for (char c : v)
    {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!std::isalnum(u) && c != '_' && c != '-' && c != '.') return false;
    }
    return true;
}

bool onlyWhitespace(std::string_view s)
{
    return std::all_of(s.begin(), s.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)); });
}

const Source* DefineLookup::find(const Source& use, const std::string& name) const
{
    if (const auto it = local.find(name); it != local.end()) return &it->second;

    const auto it = global.find(name);
    if (it == global.end()) return nullptr;

    const Source* found = nullptr;
    std::string owners;
    size_t count = 0;
    for (const auto& [owner, def] : it->second)
    {
        if (owner == file) continue;
        found = def;
        ++count;
        owners += (owners.empty() ? "'" : ", '") + owner + "'";
    }
    if (count > 1) failAt(file, use, "'" + name + "' is defined in several files: " + owners);
    return found;
}

void expandUses(Source& e, const DefineLookup& defs, std::vector<std::string>& stack, const std::string& file)
{
    std::vector<Source> out;
    out.reserve(e.children.size());

    for (Source& c : e.children)
    {
        if (c.isText()) { out.push_back(std::move(c)); continue; }

        if (c.element == DEFINE_TAG) failAt(file, c, "a define belongs at the top level of the file");

        if (c.element != USE_TAG)
        {
            expandUses(c, defs, stack, file);
            out.push_back(std::move(c));
            continue;
        }

        const std::string name(attributeOf(c, "name"));
        if (name.empty()) failAt(file, c, "needs a name");
        const Source* def = defs.find(c, name);
        if (!def) failAt(file, c, "names '" + name + "', which no <define> declares");
        if (std::find(stack.begin(), stack.end(), name) != stack.end()) failAt(file, c, "'" + name + "' uses itself");
        if (!c.children.empty() || !onlyWhitespace(c.text)) failAt(file, c, "has no content");

        Source holder;
        holder.children = def->children;
        stack.push_back(name);
        expandUses(holder, defs, stack, file);
        stack.pop_back();

        Source wrapper;
        wrapper.element = "section";
        for (const auto& [key, value] : c.attributes)
        {
            if (key == "name") continue;
            if (key != "if" && key != "unless" && key != "if-cmd" && key != "unless-cmd" && key != "cmd")
                failAt(file, c, "unknown attribute '" + key + "'");
            wrapper.attributes.emplace_back(key, value);
        }

        if (wrapper.attributes.empty())
        {
            for (Source& k : holder.children) out.push_back(std::move(k));
            continue;
        }

        wrapper.attributes.emplace(wrapper.attributes.begin(), "indent", "0");
        wrapper.children = std::move(holder.children);
        out.push_back(std::move(wrapper));
    }
    e.children = std::move(out);
}

// Takes the <define>s off the root of a file; they are expanded into the uses of every file once all are read.
Defines takeDefines(Source& root, const std::string& file)
{
    Defines defs;
    std::vector<Source> kept;
    for (Source& c : root.children)
    {
        if (c.isText() || c.element != DEFINE_TAG) { kept.push_back(std::move(c)); continue; }

        const std::string name(attributeOf(c, "name"));
        if (!isNcName(name)) failAt(file, c, "needs a name");
        if (!defs.emplace(name, std::move(c)).second) failAt(file, c, "'" + name + "' is defined twice");
    }
    root.children = std::move(kept);
    return defs;
}
}
