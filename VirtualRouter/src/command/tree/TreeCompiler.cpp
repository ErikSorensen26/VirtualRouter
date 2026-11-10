// TreeCompiler.cpp

#include <utils/Json.hpp>
#include "TreeCompiler.h"
#include "CommandTree.h"
#include "nodes/Command.h"
#include "command/tree/nodes/GrammarKeys.h"
#include "registry/config/ConfigFieldResolver.hpp"
#include "registry/action/ActionFieldResolver.hpp"
#include "cli/modes/Mode.hpp"
#include "utils/TokenHash.hpp"
#include <deque>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <unordered_map>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <cctype>

namespace cli::tree::compiler
{
namespace
{
const ::utils::json::JsonNode* member(const ::utils::json::JsonNode& obj, std::string_view key)
{
    for (const ::utils::json::JsonNode& c : obj.children)
        if (c.name == key) return &c;
    return nullptr;
}

std::vector<const ::utils::json::JsonNode*> sortChildren(const ::utils::json::JsonNode* children)
{
    if (!children || children->type != ::utils::json::JsonNode::ARRAY) return {};

    std::vector<const ::utils::json::JsonNode*> childrenPtrs;
    childrenPtrs.reserve(children->size());

    for (auto& child : *children)
        childrenPtrs.push_back(&child);

    std::sort(childrenPtrs.begin(), childrenPtrs.end(),
        [](const ::utils::json::JsonNode* a, const ::utils::json::JsonNode* b)
        {
            if ((*a)["name"].asString() == "<cr>") return false;
            if ((*b)["name"].asString() == "<cr>") return true;
            return (*a)["name"].asString() < (*b)["name"].asString();
        }
    );

    return childrenPtrs;
}

bool subtreeEntersMode(const std::vector<const ::utils::json::JsonNode*>& subs)
{
    for (const ::utils::json::JsonNode* child : subs)
    {
        if (member(*child, KEY_MODE)) return true;
        if (subtreeEntersMode(sortChildren(member(*child, KEY_SUBCOMMANDS)))) return true;
    }
    return false;
}

// A misspelled key is not inert: "subcommads" silently costs the whole subtree.
void rejectUnknownKeys(const ::utils::json::JsonNode& obj)
{
    for (const ::utils::json::JsonNode& c : obj.children)
    {
        bool known = false;
        for (std::string_view k : COMMAND_KEYS)
            if (c.name == k) { known = true; break; }

        if (!known)
            throw std::runtime_error("cli::grammar: unknown key '" + c.name
                + "' on command object" + (member(obj, KEY_NAME)
                    ? " '" + member(obj, KEY_NAME)->strValue + "'" : ""));
    }
}

bool isCommandArray(const ::utils::json::JsonNode& n)
{
    return n.type == ::utils::json::JsonNode::ARRAY
        && !n.children.empty()
        && n.children.front().type == ::utils::json::JsonNode::OBJECT
        && member(n.children.front(), KEY_NAME) != nullptr;
}

// Unwraps [ { "eigrp-ipv4": [...] } ]; modes sharing a prompt differ by variant.
const ::utils::json::JsonNode& variantModeDict(const ::utils::json::JsonNode& n, const std::string& who)
{
    if (n.type != ::utils::json::JsonNode::ARRAY || n.children.size() != 1
        || n.children.front().type != ::utils::json::JsonNode::OBJECT)
        throw std::runtime_error("cli::grammar: '" + who
            + "' is neither a command array nor a single-object variant list");
    return n.children.front();
}

// Resolves "prompt" or "prompt/variant" against CLI_MODE_TABLE, not the mode files.
uint16_t resolveMode(std::string_view spec, const std::string& who)
{
    std::string_view prompt = spec;
    std::string_view variant;
    if (size_t sep = spec.find('/'); sep != std::string_view::npos)
    {
        prompt  = spec.substr(0, sep);
        variant = spec.substr(sep + 1);
    }

    size_t i = 0;
#define X(name, ...) \
    { \
        constexpr auto path = cli::makePath(__VA_ARGS__); \
        if (path[0] == prompt \
            && ((path.size() > 1 ? path[1] : std::string_view{}) == variant)) \
            return static_cast<uint16_t>(i); \
        ++i; \
    }
    CLI_MODE_TABLE
#undef X

    throw std::runtime_error("cli::grammar: '" + who + "' names mode '"
        + std::string(spec) + "', which is not in CLI_MODE_TABLE");
}

uint32_t propertyFlag(std::string_view p)
{
    if (p == "negate")               return CommandNode::NEGATE;
    if (p == "negate_all")           return CommandNode::NEGATE_ALL;
    if (p == "negate_hide")          return CommandNode::NEGATE_HIDE;
    if (p == "negate_show")          return CommandNode::NEGATE_SHOW;
    if (p == "recursive")            return CommandNode::RECURSIVE;
    if (p == "multi_use")            return CommandNode::MULTI_USE;
    if (p == "recurse")              return CommandNode::RECURSE;
    if (p == "recurse_exclude_all")  return CommandNode::RECURSE_EXCLUDE_ALL;
    if (p == "recurse_hide")         return CommandNode::RECURSE_HIDE;
    if (p == "recurse_show_all")     return CommandNode::RECURSE_SHOW_ALL;
    if (p == "mode_exit")            return CommandNode::MODE_EXIT;
    if (p == "carries_scope")        return CommandNode::MODE_CHANGE_CARRIES_SCOPE;
    throw std::runtime_error("cli::grammar: unknown property '" + std::string(p) + "'");
}

// Splits "Registry::field[::member]"; a fourth part stays in member and fails to resolve.
struct RegKey
{
    std::string_view registry;
    std::string_view field;   // Empty for a registry root, which names no field.
    std::string_view member;  // Empty unless the key names a tuple member.
};

RegKey splitRegKey(std::string_view key)
{
    size_t sep = key.find("::");
    if (sep == std::string_view::npos)
        return {key, {}, {}};

    std::string_view rest = key.substr(sep + 2);

    size_t sep2 = rest.find("::");
    if (sep2 == std::string_view::npos)
        return {key.substr(0, sep), rest, {}};

    return {key.substr(0, sep), rest.substr(0, sep2), rest.substr(sep2 + 2)};
}

// Throws rather than missing silently: an unresolved name is a typo or a stale rename.
uint16_t resolveConfigRegistry(std::string_view name, const std::string& who)
{
    uint16_t id = config::findRegistry(config::RegistryEntries{},
                                       ::utils::tokenHash(name));
    if (id == config::NOT_FOUND)
        throw std::runtime_error("cli::grammar: '" + who
            + "' names unknown registry '" + std::string(name) + "'");
    return id;
}

uint16_t resolveActionRegistry(std::string_view name, const std::string& who)
{
    uint16_t id = action::findRegistry(action::RegistryEntries{},
                                       ::utils::tokenHash(name));
    if (id == action::ACTION_NOT_FOUND)
        throw std::runtime_error("cli::grammar: '" + who
            + "' names unknown action registry '" + std::string(name) + "'");
    return id;
}

uint16_t resolveField(uint16_t registry, std::string_view regName,
                      std::string_view name, const std::string& who)
{
    uint16_t idx = config::findFieldIn(config::RegistryEntries{}, registry,
                                       ::utils::tokenHash(name));
    if (idx == config::NOT_FOUND)
        throw std::runtime_error("cli::grammar: '" + who
            + "' names unknown field '" + std::string(name) + "' in registry '"
            + std::string(regName) + "'");
    return idx;
}

// A mode names a bare registry; a "::" here is a command key that landed on it by mistake.
uint16_t modeRegistryName(const ::utils::json::JsonNode& cfg, const std::string& who)
{
    if (cfg.type != ::utils::json::JsonNode::STRING)
        throw std::runtime_error("cli::grammar: mode '" + who
            + "' has a non-string registry");

    RegKey key = splitRegKey(cfg.strValue);
    if (!key.field.empty() || !key.member.empty())
        throw std::runtime_error("cli::grammar: mode '" + who
            + "' names field '" + std::string(key.field)
            + "'; a mode names only a registry");

    return resolveConfigRegistry(key.registry, who);
}

// Case-insensitive lookup: "Registry" for "registry" would silently cost a mode its binding.
const ::utils::json::JsonNode* memberLoose(const ::utils::json::JsonNode& obj, std::string_view key)
{
    if (const ::utils::json::JsonNode* exact = member(obj, key)) return exact;

    for (const ::utils::json::JsonNode& c : obj.children)
    {
        if (c.name.size() != key.size()) continue;
        bool same = true;
        for (size_t i = 0; i < key.size() && same; ++i)
            same = std::tolower(static_cast<unsigned char>(c.name[i]))
                == std::tolower(static_cast<unsigned char>(key[i]));
        if (same) return &c;
    }
    return nullptr;
}

// One mode grammar file; borrows the parsed document, so it stays freely movable.
struct ModeFile
{
    std::string name;      // The prompt; half of the key getMode looks up.
    std::string variant;   // "variant" key, or empty.
    std::string prompt;
    std::string origin;    // Source filename, for diagnostics only.
    uint16_t registry = ModeEntryNode::REGISTRY_NONE;
    const ::utils::json::JsonNode* commands = nullptr;
};

// One file of shared variable definitions. Several merge into one table.
struct VarsFile
{
    const ::utils::json::JsonNode* root = nullptr;
    std::string origin;    // Source filename, for diagnostics only.
};

// Checks every registry fits what regId can index.
struct RegBuilder
{
    template <typename Entry>
    void operator()()
    {
        using Enum = typename Entry::type;
        constexpr std::size_t count = config::registrySlotsV<Enum>;

        static_assert(count <= CommandNode::REGISTRY_FIELD_ENUM_MASK,
            "registry has more fields than regId's enum field can index");
    }
};

// One call site's arguments, by name; a vector beats a map at this size.
using Args = std::vector<std::pair<std::string, std::string>>;

// Holds the emit state threaded through every step; the sections and strings live in the context.
struct TreeEmitter
{
    command::CompileContext& ctx;
    std::vector<ModeEntryNode>& modes;
    std::vector<CommandNode>& nodes;

    // A node's parent, by index, while the tree is still being built; the binary records none.
    static constexpr uint32_t NO_PARENT = 0xFFFFFFFFu;
    std::vector<uint32_t> parents;

    std::unordered_map<std::string, const ::utils::json::JsonNode*> variables;
    std::deque<Args> argStore;

    std::vector<std::string> deferKeys;

    TreeEmitter(command::CompileContext& ctx, Output& out, const std::vector<VarsFile>& varsFiles)
        : ctx(ctx), modes(out.modes), nodes(out.nodes)
    {
        config::forEachRegistryId(config::RegistryEntries{}, RegBuilder{});

        for (const VarsFile& f : varsFiles)
            for (const ::utils::json::JsonNode& v : f.root->children)
            {
                if (!isCommandArray(v)) continue;

                auto [it, fresh] = variables.emplace(v.name, &v);
                if (!fresh)
                    throw std::runtime_error("cli::grammar: '" + f.origin
                        + "' redefines variable '" + v.name + "'");
            }
    }

    /**
     * @brief Interns one string and returns its id.
     *
     * The grammar repeats itself heavily -- "<cr>" alone lands here 19.5k times,
     * and descriptions are copied verbatim across every mode that shares a
     * command -- so identical text is stored once and every user gets the same
     * id. An empty string is absent rather than interned, which is what lets a
     * node distinguish "no description" from one that happens to be blank.
     */
    uint16_t internStr(std::string_view s)
    {
        const uint32_t id = ctx.strings.intern(s);
        if (id == command::StringPool::NONE) return CommandNode::STR_NONE;

        if (id >= TreePatch::ID_BIAS)
            throw std::runtime_error("cli::grammar: interned string count exceeds "
                + std::to_string(TreePatch::ID_BIAS));

        return static_cast<uint16_t>(id);
    }

    /// The text behind an id, for diagnostics emitted while flattening.
    std::string_view strAt(uint16_t id) const
    {
        if (id == CommandNode::STR_NONE) return {};
        return ctx.strings.text(id);
    }

    // The variable a "<name>" refers to, or null when the name is not one.
    const ::utils::json::JsonNode* variableFor(std::string_view nm) const
    {
        if (nm.size() <= 2 || nm.front() != '<' || nm.back() != '>') return nullptr;
        auto it = variables.find(std::string(nm.substr(1, nm.size() - 2)));
        return it == variables.end() ? nullptr : it->second;
    }

    const Args& internArgs(const ::utils::json::JsonNode& obj, const std::string& site,
                           const Args* outer)
    {
        if (obj.type != ::utils::json::JsonNode::OBJECT)
            throw std::runtime_error("cli::grammar: '" + site + "' has a non-object "
                + std::string(KEY_ARGS));

        Args a;
        for (const ::utils::json::JsonNode& p : obj.children)
        {
            if (p.type != ::utils::json::JsonNode::STRING)
                throw std::runtime_error("cli::grammar: '" + site + "' argument '"
                    + p.name + "' is not a string");

            for (const auto& [k, _] : a)
                if (k == p.name)
                    throw std::runtime_error("cli::grammar: '" + site
                        + "' passes argument '" + p.name + "' twice");

            // A "$name" value forwards what this site was itself given.
            if (p.strValue.size() > 1 && p.strValue.front() == ARG_SIGIL)
            {
                std::string_view want(p.strValue);
                want.remove_prefix(1);

                const std::string* found = nullptr;
                if (outer)
                    for (const auto& [an, av] : *outer)
                        if (an == want) { found = &av; break; }

                if (found) a.emplace_back(p.name, *found);
                continue;
            }

            a.emplace_back(p.name, p.strValue);
        }

        argStore.push_back(std::move(a));
        return argStore.back();
    }

    // One child slot after variable expansion, with the args in scope for it.
    struct Slot
    {
        const ::utils::json::JsonNode* src;
        std::vector<const ::utils::json::JsonNode*> cont;
        const Args* args;
    };

    // One queued node waiting to be emitted, plus the context it inherits.
    struct Frame
    {
        uint32_t idx;
        const ::utils::json::JsonNode* src;
        std::vector<const ::utils::json::JsonNode*> cont; // Site subcommands to graft at a dead-end.
        const Args* args;     // What the call site passed in, if anything.
        uint16_t expect = REGISTRY_ANY;
        uint32_t parent = NO_PARENT;
    };

    // No ancestor has rescoped, so any registry is in scope.
    static constexpr uint16_t REGISTRY_ANY = UINT16_MAX;

    // Expands variable references into slots; active catches one reaching itself.
    void resolveChildren(const std::vector<const ::utils::json::JsonNode*>& kids, const std::vector<const ::utils::json::JsonNode*>& cont,
                         const Args* args, std::vector<const ::utils::json::JsonNode*>& active,
                         std::vector<Slot>& out)
    {
        for (const ::utils::json::JsonNode* c : kids)
        {
            const ::utils::json::JsonNode* name = member(*c, KEY_NAME);
            const ::utils::json::JsonNode* var = (name && name->type == ::utils::json::JsonNode::STRING)
                                ? variableFor(name->strValue) : nullptr;
            if (!var)
            {
                out.push_back({c, cont, args});
                continue;
            }

            // A variable that reaches itself would expand forever.
            if (std::find(active.begin(), active.end(), var) != active.end())
                throw std::runtime_error("cli::grammar: variable '"
                    + name->strValue + "' references itself");

            const ::utils::json::JsonNode* subs = member(*c, KEY_SUBCOMMANDS);
            std::vector<const ::utils::json::JsonNode*> siteCont = (subs && !subs->children.empty())
                ? [&]{ std::vector<const ::utils::json::JsonNode*> v; for (auto& s : *subs) v.push_back(&s); return v; }()
                : cont;

            const Args* siteArgs = args;
            if (const ::utils::json::JsonNode* a = member(*c, KEY_ARGS))
                siteArgs = &internArgs(*a, name->strValue, args);

            std::vector<const ::utils::json::JsonNode*> varChildren;
            for (auto& s : *var) varChildren.push_back(&s);

            active.push_back(var);
            resolveChildren(varChildren, siteCont, siteArgs, active, out);
            active.pop_back();
        }
    }

    // Reserves a contiguous run for one node's children and queues them.
    void emitChildren(std::deque<Frame>& queue, CommandNode& n, uint32_t nIdx,
                      const std::vector<const ::utils::json::JsonNode*>& kids, const std::vector<const ::utils::json::JsonNode*>& cont,
                      const Args* args, uint16_t expect)
    {
        std::vector<const ::utils::json::JsonNode*> active;
        std::vector<Slot> slots;
        resolveChildren(kids, cont, args, active, slots);
        if (slots.empty()) return;

        std::stable_sort(slots.begin(), slots.end(), [](const Slot& a, const Slot& b)
        {
            std::string_view an = (*a.src)["name"].asString();
            std::string_view bn = (*b.src)["name"].asString();
            if (an == "<cr>") return false;
            if (bn == "<cr>") return true;
            return an < bn;
        });

        uint32_t count = static_cast<uint32_t>(slots.size());
        if (count > UINT16_MAX)
            throw std::runtime_error("cli::grammar: subcommand count exceeds uint16");

        if (count > MAX_TRACKED_SIBLINGS && n.has(CommandNode::RECURSIVE))
            throw std::runtime_error("cli::grammar: recursive set of "
                + std::to_string(count) + " exceeds the "
                + std::to_string(MAX_TRACKED_SIBLINGS) + " sibling mask limit");

        uint32_t firstChild = static_cast<uint32_t>(nodes.size());
        nodes.resize(nodes.size() + count);
        parents.resize(nodes.size(), NO_PARENT);
        n.subcmdOff = firstChild;
        n.subcmdSiz = static_cast<uint16_t>(count);
        for (uint32_t i = 0; i < count; ++i)
            queue.push_back({firstChild + i, slots[i].src,
                             slots[i].cont, slots[i].args, expect, nIdx});
    }

    /**
     * @brief Binds "Registry::entry::member" naming an ancestor action's Arg tuple member.
     *
     * An action node ("action": "EigrpActions::CLEAR_NEIGHBORS") binds no field of
     * its own to hang a "Registry::field::member" off of -- there is no field, only
     * the entry's Arg type. A child naming that Arg's member still spells the
     * registry and entry out in full (matching the ancestor's own action binding,
     * checked for safety) so the grammar stays self-describing; it is bound here
     * rather than through bindConfig's config path because the member index is
     * resolved against config::RegistryEntries there but must resolve against
     * action::RegistryEntries here.
     *
     * Returns false when @p key names no action registry at all, leaving the
     * caller to report it as an unknown config registry.
     */
    bool bindActionTupleMember(CommandNode& n, const RegKey& key, uint32_t parentIdx,
                               const std::string& emitName)
    {
        uint16_t reg = action::findRegistry(action::RegistryEntries{},
                                            ::utils::tokenHash(key.registry));
        if (reg == action::ACTION_NOT_FOUND) return false;

        if (parentIdx == NO_PARENT || !nodes[parentIdx].hasAction())
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names action entry member '" + std::string(key.registry) + "::"
                + std::string(key.field) + "', but its parent binds no action for it to qualify");

        const CommandNode& parent = nodes[parentIdx];
        if (parent.fieldRegistryId() != reg)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names action registry '" + std::string(key.registry)
                + "', but its parent's action is in a different registry");

        if (key.member.empty())
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names action entry '" + std::string(key.registry) + "::"
                + std::string(key.field) + "' without a member; use"
                " \"Registry::entry::member\"");

        uint16_t memberIdx = action::findActionTupleMemberAt(
            action::RegistryEntries{}, reg, static_cast<uint16_t>(parent.enumIndex()),
            ::utils::tokenHash(key.member));

        if (memberIdx == config::TUPLE_NOT_FOUND)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names tuple member '" + std::string(key.member)
                + "' of '" + std::string(key.registry) + "::" + std::string(key.field)
                + "', which has no such member (or its Arg names no tuple schema)");

        if (memberIdx >= CommandNode::REGISTRY_EXT_NONE)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' tuple member index " + std::to_string(memberIdx)
                + " does not fit configExt");

        n.regId = parent.regId;
        n.flags |= CommandNode::ACTION;
        n.regExt = static_cast<uint8_t>(memberIdx);
        n.flags |= CommandNode::TUPLE_CHANGE;

        return true;
    }

    /**
     * @brief Binds the two-part "Schema::member" spelling, which names the field only
     * by the tuple schema it stores. Returns false when the first token is not
     * an ambiguous-eligible schema name at all, leaving the key to be tried
     * against bindActionTupleMember and finally read as "Registry::field".
     *
     * A schema stored by more than one field (a field per direction, e.g.
     * distribute-list's DISTRIBUTE_LIST_IN/_OUT) leaves the field genuinely
     * unresolved rather than ambiguous: every field storing one schema names
     * its members alike, so the member index resolves the same regardless of
     * which one is meant, and only the field itself is left open. That is
     * bound here with regId holding the schema's own type hash in place of a
     * packed registry/field -- see CommandNode::hasAmbiguousTuple() -- and
     * resolved for real at execution time, against whichever concrete write
     * of the same schema shares the line (TupleStaging.hpp's
     * resolveAmbiguousTuples). A line naming only ambiguous writes of a
     * schema, with nothing concrete to resolve them against, fails there.
     *
     * Only a schema declared with DEFINE_CONFIG_TUPLE_SCHEMA_AMBIGUOUS matches
     * here (see config::findTupleField); a plain schema's name, or any other
     * mistyped first token, simply returns false rather than being resolved.
     */
    bool bindTupleSchema(CommandNode& n, const RegKey& key,
                         const std::string& emitName)
    {
        const uint32_t typeHash = ::utils::tokenHash(key.registry);
        config::TupleFieldLookup found = config::findTupleField(
            config::RegistryEntries{}, typeHash);

        if (found.count == 0) return false;

        uint16_t memberIdx = config::findTupleMemberAt(
            config::RegistryEntries{}, found.registry, found.field,
            ::utils::tokenHash(key.field));

        if (memberIdx == config::TUPLE_NOT_FOUND)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names member '" + std::string(key.field) + "', which '"
                + std::string(key.registry) + "' does not declare");

        if (memberIdx >= CommandNode::REGISTRY_EXT_NONE)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' tuple member index " + std::to_string(memberIdx)
                + " does not fit configExt");

        n.regExt = static_cast<uint8_t>(memberIdx);
        n.flags |= CommandNode::TUPLE_CHANGE;

        if (found.count == 1)
        {
            n.regId = CommandNode::packConfig(found.registry, found.field);
        }
        else
        {
            n.regId = typeHash;
            n.flags |= CommandNode::AMBIGUOUS_TUPLE;
        }

        return true;
    }

    // Binds "Registry::field[::member]" or "Schema::member".
    void bindConfig(CommandNode& n, const std::string& cfg, uint32_t parentIdx,
                    const std::string& emitName, std::string& cfgKeyText)
    {
        cfgKeyText = cfg;

        RegKey key = splitRegKey(cfg);

        if (!key.field.empty())
        {
            uint16_t probe = config::findRegistry(config::RegistryEntries{},
                                                   ::utils::tokenHash(key.registry));
            if (probe == config::NOT_FOUND)
            {
                if (key.member.empty() && bindTupleSchema(n, key, emitName)) return;
                if (bindActionTupleMember(n, key, parentIdx, emitName)) return;
            }
        }

        uint16_t reg = resolveConfigRegistry(key.registry, emitName);

        if (key.field.empty())
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names registry '" + std::string(key.registry)
                + "' without a field; use \"Registry::field\"");

        uint16_t fieldIdx = resolveField(reg, key.registry, key.field, emitName);

        if (reg > CommandNode::REGISTRY_FIELD_MAX_REGISTRY)
            throw std::runtime_error("cli::grammar: registry id " + std::to_string(reg)
                + " exceeds what regId can encode; raise REGISTRY_FIELD_ENUM_BITS");

        n.regId = CommandNode::packConfig(reg, fieldIdx);

        if (!key.member.empty())
        {
            uint16_t memberIdx = config::findTupleMemberAt(
                config::RegistryEntries{}, reg, fieldIdx,
                ::utils::tokenHash(key.member));

            if (memberIdx == config::TUPLE_NOT_FOUND)
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' names tuple member '" + std::string(key.member)
                    + "' of '" + std::string(key.registry) + "::"
                    + std::string(key.field) + "', which has no such member"
                    + " (or names no tuple schema)");

            if (memberIdx >= CommandNode::REGISTRY_EXT_NONE)
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' tuple member index " + std::to_string(memberIdx)
                    + " does not fit configExt");

            n.regExt = static_cast<uint8_t>(memberIdx);
            n.flags |= CommandNode::TUPLE_CHANGE;
        }
    }

    // Binds "Registry::action"; the registry is an action-only enum, not a config field.
    void bindAction(CommandNode& n, const std::string& act,
                    const std::string& emitName, std::string& actKeyText)
    {
        actKeyText = act;

        RegKey key = splitRegKey(act);

        if (key.field.empty() || !key.member.empty())
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names action '" + act
                + "', which is not of the form \"Registry::action\"");

        uint16_t reg = resolveActionRegistry(key.registry, emitName);

        uint16_t actionIdx = action::findActionIn(action::RegistryEntries{}, reg,
                                                   ::utils::tokenHash(key.field));

        if (actionIdx == action::ACTION_NOT_FOUND)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names unknown action '" + std::string(key.field)
                + "' in registry '" + std::string(key.registry) + "'");

        if (reg > CommandNode::REGISTRY_FIELD_MAX_REGISTRY)
            throw std::runtime_error("cli::grammar: registry id " + std::to_string(reg)
                + " exceeds what regId can encode; raise REGISTRY_FIELD_ENUM_BITS");

        n.regId = CommandNode::packConfig(reg, actionIdx);
        n.flags |= CommandNode::ACTION;
    }

    // Sets the bound field to one member of its enum type.
    void bindEnum(CommandNode& n, const std::string& en,
                  const std::string& emitName, const std::string& cfgKeyText)
    {
        if (!n.hasConfig())
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names enum '" + en + "' but no "
                + std::string(KEY_CONFIG) + (n.hasAction()
                    ? "; an action has no field for an enum to qualify"
                    : "; an enum needs the field it sets"));

        if (n.hasAmbiguousTuple())
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names enum '" + en + "' on '" + cfgKeyText
                + "', whose registry is not yet known; an ambiguous tuple write"
                " needs a concrete sibling to resolve through, and cannot also"
                " carry its own enum");

        RegKey ek = splitRegKey(en);
        if (ek.field.empty() || !ek.member.empty())
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' enum '" + en
                + "' is not of the form \"Type::MEMBER\"");

        const bool onTupleMember = n.has(CommandNode::TUPLE_CHANGE);

        config::EnumResolution res = config::resolveEnumAt(
            config::RegistryEntries{},
            n.fieldRegistryId(), static_cast<uint16_t>(n.enumIndex()),
            onTupleMember ? n.regExt : config::TUPLE_NOT_FOUND,
            ::utils::tokenHash(ek.registry), ::utils::tokenHash(ek.field));

        if (!res.fieldIsEnum)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names enum '" + en + "' but its "
                + (onTupleMember ? "tuple member" : "field") + " '"
                + cfgKeyText + "' is not a registered enum type");

        if (!res.typeMatched)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names enum type '" + std::string(ek.registry)
                + "' but its field is '" + std::string(res.fieldTypeName) + "'");

        if (res.index == registry::ENUM_NOT_FOUND)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names member '" + std::string(ek.field)
                + "', which '" + std::string(res.fieldTypeName) + "' does not declare");

        if (onTupleMember)
        {
            const uint16_t member = n.regExt;

            if (member > CommandNode::TUPLE_ENUM_MAX)
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' tuple member index " + std::to_string(member)
                    + " does not fit an enum-valued member, which holds "
                    + std::to_string(CommandNode::TUPLE_ENUM_BITS) + " bits");

            if (res.index > CommandNode::TUPLE_ENUM_MAX)
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' enum member index " + std::to_string(res.index)
                    + " does not fit a tuple member, which holds "
                    + std::to_string(CommandNode::TUPLE_ENUM_BITS) + " bits");

            n.regExt = CommandNode::packTupleEnum(member, res.index);
            n.flags |= CommandNode::TUPLE_ENUM;
            return;
        }

        if (res.index >= CommandNode::REGISTRY_EXT_NONE)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' enum member index " + std::to_string(res.index)
                + " does not fit configExt");

        n.regExt = static_cast<uint8_t>(res.index);
        n.flags |= CommandNode::ENUM_CHANGE;
        if (res.isBitMap)
            n.flags |= CommandNode::ENUM_BITMAP;
    }

    /**
     * @brief The id a deferral key is stored under, assigning one if the key is new.
     *
     * Numbered rather than hashed. deferKeyId is a uint16 with 0xFFFF spoken
     * for, so a hash would have to be truncated and two keys colliding would
     * resolve each other's -- silently, and only in a grammar large enough to
     * reach the collision. Positions cannot collide, and running out of them
     * is a build error rather than a wrong answer at runtime.
     */
    uint16_t resolveDeferKeyId(const std::string& key, const std::string& emitName,
                               std::string_view which)
    {
        if (key.empty())
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' has an empty " + std::string(which));

        for (size_t i = 0; i < deferKeys.size(); ++i)
            if (deferKeys[i] == key) return static_cast<uint16_t>(i);

        if (deferKeys.size() >= CommandNode::REGISTRY_EXT_NONE)
            throw std::runtime_error("cli::grammar: '" + emitName + "' names key '"
                + key + "', which is deferral key "
                + std::to_string(deferKeys.size())
                + "; deferKeyId holds "
                + std::to_string(CommandNode::REGISTRY_EXT_NONE));

        deferKeys.push_back(key);
        return static_cast<uint16_t>(deferKeys.size() - 1);
    }

    /**
     * @brief Holds this command's value under a key instead of writing it now.
     *
     * The field named here, if any, is still checked. A deferred node may also
     * name no field: it then inherits one from whichever resolver its key
     * pairs with at execution time (@ref Executor::mergeDeferredResolver) --
     * needed when one deferred word feeds resolvers that write different
     * fields, e.g. filter-list's shared WORD resolved by either `in` or `out`.
     * The key's id lives in its own deferKeyId field, apart from configExt, so
     * a deferral composes freely with an enum, tuple or mode binding on the
     * same node.
     */
    void bindDeferred(CommandNode& n, const std::string& key,
                      const std::string& emitName)
    {
        n.deferKeyId = resolveDeferKeyId(key, emitName, KEY_DEFERRED);
        n.flags |= CommandNode::DEFERRED;
    }

    /**
     * @brief Marks this command as the source a deferred key waits on.
     *
     * Numbered out of the same table bindDeferred uses, so the ids pair up. It
     * binds no field: what it resolves is whatever deferred commands named the
     * key, which may sit anywhere in the grammar and in any registry.
     */
    void bindResolver(CommandNode& n, const std::string& key,
                      const std::string& emitName)
    {
        if (n.flags & CommandNode::DEFERRED)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' is both deferred and a resolver; deferKeyId holds one key");

        n.deferKeyId = resolveDeferKeyId(key, emitName, KEY_RESOLVER);
        n.flags |= CommandNode::RESOLVER;
    }

    /**
     * @brief Marks this command as narrowing the repeat set by name once used.
     *
     * Unlike `recurse_exclude_all`, which is a plain property flag that ends the
     * whole repeat set, this names which siblings are affected -- so it needs a
     * payload and can't just be a `properties` entry. The CSV is interned as one
     * string rather than resolved to sibling ordinals here: the node doesn't yet
     * know its final sibling set when this runs, and traversal already has
     * @ref Command::find to match a name against one.
     *
     * @p include picks which way the list reads: false drops the names it
     * holds, true drops everything but them. Both spellings share one payload
     * slot, so a node may carry only one of the two keys.
     */
    void bindRecurseExclude(CommandNode& n, const std::string& csv,
                            const std::string& emitName, bool include)
    {
        const std::string_view key = include ? KEY_RECURSE_INCLUDE : KEY_RECURSE_EXCLUDE;

        if (csv.empty())
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' has an empty " + std::string(key));

        if (n.flags & CommandNode::RECURSE_EXCLUDE)
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' names both " + std::string(KEY_RECURSE_EXCLUDE) + " and "
                + std::string(KEY_RECURSE_INCLUDE) + "; a member keeps one list");

        n.recurseExcludeId = internStr(csv);
        n.flags |= CommandNode::RECURSE_EXCLUDE;
        if (include) n.flags |= CommandNode::RECURSE_INCLUDE;
    }

    /**
     * @brief Populates one CommandNode from its JSON object and returns its children.
     *
     * Validates the required `name`/`description` keys, resolves any `$var`
     * references against @p args, and writes the node's flags, config binding
     * and properties. The returned pointer is pushed back onto the breadth-first
     * queue that drives tree construction.
     *
     * @param n      Node to fill in; must already be allocated.
     * @param src    JSON object describing the command.
     * @param args   Variable bindings from the calling definition, or `nullptr`.
     * @param expect In/out. On entry, the registry this node must bind to, or
     *               `REGISTRY_ANY`. Narrowed to the mode's registry when the
     *               node is a mode boundary, constraining its whole subtree.
     * @return The node's `subcommands` array, or `nullptr` if it is a leaf.
     * @throws std::runtime_error On any malformed or contradictory grammar
     *         object; the message names the offending command.
     */
    const ::utils::json::JsonNode* emitCommand(CommandNode& n, uint32_t parentIdx,
                                const ::utils::json::JsonNode& src, const Args* args,
                                uint16_t& expect)
    {
        rejectUnknownKeys(src);

        const ::utils::json::JsonNode* name = member(src, KEY_NAME);
        if (!name)
            throw std::runtime_error("cli::grammar: command object missing '"
                + std::string(KEY_NAME) + "'");
        if (name->type != ::utils::json::JsonNode::STRING)
            throw std::runtime_error("cli::grammar: command object has a non-string '"
                + std::string(KEY_NAME) + "'");
        if (name->strValue.empty())
            throw std::runtime_error("cli::grammar: command object has an empty '"
                + std::string(KEY_NAME) + "'");

        const ::utils::json::JsonNode* desc = member(src, KEY_DESCRIPTION);
        if (!desc)
            throw std::runtime_error("cli::grammar: '" + name->strValue
                + "' has no '" + std::string(KEY_DESCRIPTION) + "'");
        if (desc->type != ::utils::json::JsonNode::STRING)
            throw std::runtime_error("cli::grammar: '" + name->strValue
                + "' has a non-string '" + std::string(KEY_DESCRIPTION) + "'");

        const std::string& emitName = name->strValue;

        bool argUnbound = false;

        auto keyValue = [&](std::string_view key) -> const std::string*
        {
            const ::utils::json::JsonNode* k = member(src, key);
            if (!k) return nullptr;

            if (k->type != ::utils::json::JsonNode::STRING)
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' has a non-string " + std::string(key));

            if (k->strValue.empty() || k->strValue.front() != ARG_SIGIL)
                return &k->strValue;

            std::string_view want(k->strValue);
            want.remove_prefix(1);

            if (args)
                for (const auto& [an, av] : *args)
                    if (an == want) return &av;

            argUnbound = true;
            return nullptr;
        };

        n.nameId = internStr(emitName);
        n.descId = internStr(desc->strValue);

        if (const ::utils::json::JsonNode* props = member(src, KEY_PROPERTIES))
            for (const ::utils::json::JsonNode& p : props->children)
                n.flags |= propertyFlag(p.strValue);

        if (emitName == "exit" || emitName == "end"
            || emitName == "exit-address-family" || emitName == "exit-af-interface")
            n.flags |= CommandNode::MODE_EXIT;

        if (const ::utils::json::JsonNode* sup = member(src, KEY_SUPPORT))
        {
            if (sup->type != ::utils::json::JsonNode::BOOL)
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' has a non-boolean " + std::string(KEY_SUPPORT));
        }

        std::string cfgKeyText;
        bool isTraverseKey = false;

        // "Registry::field" binds this command to a config field.
        if (const std::string* cfg = keyValue(KEY_CONFIG))
        {
            bindConfig(n, *cfg, parentIdx, emitName, cfgKeyText);

            if (n.hasConfig() && !n.hasAmbiguousTuple() && expect != REGISTRY_ANY
                && n.fieldRegistryId() != expect)
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' binds '" + cfgKeyText + "', but an outer command rescoped"
                    " to registry " + std::to_string(expect)
                    + "; every config below a rescope names that registry");
        }

        // "Registry::action" binds this command to a registry's action entry.
        if (const std::string* act = keyValue(KEY_ACTION))
        {
            if (n.hasConfig())
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' names both " + std::string(KEY_CONFIG) + " and "
                    + std::string(KEY_ACTION) + "; regId holds one binding");

            bindAction(n, *act, emitName, cfgKeyText);
        }

        // "Registry::field" naming a container; rescopes the rest of the line, writes nothing.
        if (const std::string* trav = keyValue(KEY_TRAVERSE))
        {
            if (n.hasConfig() || n.hasAction())
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' names " + std::string(KEY_TRAVERSE) + " alongside "
                    + std::string(KEY_CONFIG) + " or " + std::string(KEY_ACTION)
                    + "; regId holds one binding");

            bindConfig(n, *trav, parentIdx, emitName, cfgKeyText);
            isTraverseKey = true;

            if (expect != REGISTRY_ANY && n.fieldRegistryId() != expect)
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' names " + std::string(KEY_TRAVERSE) + " '" + cfgKeyText
                    + "', but an outer command rescoped to registry "
                    + std::to_string(expect)
                    + "; every config below a rescope names that registry");

            if (n.flags & (CommandNode::TUPLE_CHANGE | CommandNode::ENUM_CHANGE))
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' names " + std::string(KEY_TRAVERSE) + " with a tuple or enum"
                    " member; \"Registry::field\" alone names the container");
        }

        // A show format name; renders against the caller's current scope, binds no field.
        if (const std::string* fmt = keyValue(KEY_SHOW))
        {
            if (n.hasConfig() || n.hasAction() || n.hasTraverse())
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' names " + std::string(KEY_SHOW) + " alongside "
                    + std::string(KEY_CONFIG) + ", " + std::string(KEY_ACTION) + " or "
                    + std::string(KEY_TRAVERSE) + "; regId holds one binding");

            if (fmt->empty())
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' has an empty " + std::string(KEY_SHOW));

            bindShow(n, *fmt);
        }

        const bool configDropped = argUnbound && !n.hasConfig() && !n.hasAction();

        // "Type::MEMBER" sets the bound field to one enum member.
        if (const std::string* en = keyValue(KEY_ENUM); en && !configDropped)
        {
            if (n.hasAmbiguousTuple())
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' names enum '" + *en + "' on '" + cfgKeyText
                    + "', whose registry is not yet known; an ambiguous tuple write"
                    " needs a concrete sibling to resolve through, and cannot also"
                    " carry its own enum");

            bindEnum(n, *en, emitName, cfgKeyText);
        }

        if (const std::string* key = keyValue(KEY_DEFERRED); key && !configDropped)
            bindDeferred(n, *key, emitName);

        if (const std::string* key = keyValue(KEY_RESOLVER); key && !configDropped)
            bindResolver(n, *key, emitName);

        if (const std::string* csv = keyValue(KEY_RECURSE_EXCLUDE))
            bindRecurseExclude(n, *csv, emitName, false);

        if (const std::string* csv = keyValue(KEY_RECURSE_INCLUDE))
            bindRecurseExclude(n, *csv, emitName, true);

        // "prompt/variant" makes this command enter that mode.
        if (const std::string* md = keyValue(KEY_MODE))
        {
            if (n.hasModeExit())
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' enters mode '" + *md + "' and also exits a mode");

            const bool carriesScope = n.flags & CommandNode::MODE_CHANGE_CARRIES_SCOPE;

            if (carriesScope && n.hasConfig())
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' enters mode '" + *md + "' with 'carries_scope' and also names "
                    + std::string(KEY_CONFIG) + "; carrying the caller's scope forward"
                    " binds no field");

            if (!carriesScope && !n.hasConfig())
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' enters mode '" + *md + "' but names no "
                    + std::string(KEY_CONFIG) + "; a mode change needs the "
                    "field its registry comes from, or the 'carries_scope' property"
                    " if it means to keep the caller's scope instead");

            if (n.flags & (CommandNode::TUPLE_CHANGE | CommandNode::ENUM_CHANGE))
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' enters a mode and also sets an enum or tuple member;"
                    " configExt holds one");

            n.regExt = static_cast<uint8_t>(resolveMode(*md, emitName));
            n.flags |= CommandNode::MODE_CHANGE;
        }
        else if (n.flags & CommandNode::MODE_CHANGE_CARRIES_SCOPE)
        {
            throw std::runtime_error("cli::grammar: '" + emitName
                + "' has property 'carries_scope' but names no " + std::string(KEY_MODE)
                + "; carries_scope only qualifies a mode change");
        }

        if (isTraverseKey)
        {
            if (n.flags & CommandNode::RESOLVER)
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' names " + std::string(KEY_TRAVERSE) + " '" + cfgKeyText
                    + "' and also resolves a deferral key; a resolver names no"
                    " field to rescope through");

            config::FieldScope scope = config::resolveScopeAt(
                config::RegistryEntries{}, n.fieldRegistryId(),
                static_cast<uint16_t>(n.enumIndex()));

            if (!scope.isContainer)
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' names " + std::string(KEY_TRAVERSE) + " '" + cfgKeyText
                    + "', which is not a container field");

            if (scope.registry >= config::registryCount)
                throw std::runtime_error("cli::grammar: '" + emitName
                    + "' names " + std::string(KEY_TRAVERSE) + " '" + cfgKeyText
                    + "', whose entries are not a registered registry");

            if (!n.hasDeferred() || subtreeEntersMode(sortChildren(member(src, KEY_SUBCOMMANDS))))
            {
                n.flags |= CommandNode::TRAVERSE;
                expect = scope.registry;
            }
        }

        return member(src, KEY_SUBCOMMANDS);
    }

    // Walks a command list breadth-first, emitting each node as it is dequeued.
    uint32_t appendCommands(const ::utils::json::JsonNode& array)
    {
        uint32_t rootIdx = static_cast<uint32_t>(nodes.size());
        nodes.emplace_back();
        parents.resize(nodes.size(), NO_PARENT);

        std::deque<Frame> queue;
        queue.push_back({rootIdx, &array, {}, nullptr});

        while (!queue.empty())
        {
            auto [idx, src, cont, args, expect, parent] = queue.front();
            queue.pop_front();

            CommandNode n{};
            parents[idx] = parent;

            // Synthetic array roots carry no grammar of their own.
            std::vector<const ::utils::json::JsonNode*> subs = src->type == ::utils::json::JsonNode::ARRAY
                                 ? sortChildren(src)
                                 : sortChildren(emitCommand(n, parent, *src, args, expect));

            if (!subs.empty())
                emitChildren(queue, n, idx, subs, cont, args, expect);
            else if (!cont.empty())
                emitChildren(queue, n, idx, cont, {}, nullptr, expect);

            nodes[idx] = n;
        }

        return rootIdx;
    }

    // One entry per command list: the mode name plus the key of the submodes reached through.
    void addEntry(const std::string& modeName, const std::string& subName,
                  const ::utils::json::JsonNode& array, uint16_t registry,
                  const std::string& prompt)
    {
        ModeEntryNode e{};
        e.registryId = registry;

        e.nameId = internStr(modeName);
        e.subId = internStr(subName);
        e.promptId = internStr(prompt);

        e.cmdOff = appendCommands(array);
        e.cmdSiz = nodes[e.cmdOff].subcmdSiz;
        modes.push_back(e);
    }

    /**
     * @brief Rejects a deferral key that only one side of the grammar names.
     *
     * Keys are discovered rather than declared, so nothing has yet checked that
     * a name was spelled the same in both places -- a typo reads as a new key,
     * and both halves flatten cleanly into a pairing that can never resolve.
     * Run once the whole grammar is walked: the two sides may sit in different
     * files, so neither is complete until every mode has been emitted.
     */
    void checkDeferKeys() const
    {
        std::vector<bool> deferred(deferKeys.size(), false);
        std::vector<bool> resolved(deferKeys.size(), false);
        std::vector<bool> hasField(deferKeys.size(), false);

        for (const CommandNode& n : nodes)
        {
            if (n.hasDeferred()) deferred[n.deferKey()] = true;
            if (n.hasResolver()) resolved[n.deferKey()] = true;
            if ((n.hasDeferred() || n.hasResolver()) && n.hasConfig())
                hasField[n.deferKey()] = true;
        }

        for (size_t i = 0; i < deferKeys.size(); ++i)
        {
            if (deferred[i] && !resolved[i])
                throw std::runtime_error("cli::grammar: key '" + deferKeys[i]
                    + "' is deferred under but nothing resolves it; a "
                    + std::string(KEY_DEFERRED) + " needs a matching "
                    + std::string(KEY_RESOLVER));

            if (resolved[i] && !deferred[i])
                throw std::runtime_error("cli::grammar: key '" + deferKeys[i]
                    + "' is resolved but nothing defers under it; a "
                    + std::string(KEY_RESOLVER) + " needs a matching "
                    + std::string(KEY_DEFERRED));

            if ((deferred[i] || resolved[i]) && !hasField[i])
                throw std::runtime_error("cli::grammar: key '" + deferKeys[i]
                    + "' is named by no command that binds a field; a "
                    + std::string(KEY_DEFERRED) + " value needs a config on "
                    "itself or on one of its resolvers");
        }
    }

    /**
     * @brief Reports a field that one line could write twice.
     *
     * Many nodes may write one field without any of them conflicting. The
     * branches of an interface name each bind the same field and only one can
     * match; a shared definition binds one field from every call site that
     * expands it; whole modes repeat a binding that is reached by different
     * paths. None of those is ambiguous, because a line walks a single
     * root-to-leaf path and meets exactly one of them.
     *
     * The test is therefore reachability rather than count: two writers matter
     * only when one is an ancestor of the other, which is the one arrangement a
     * single line can traverse both of. Then whichever runs second silently
     * wins and the first appears to do nothing. Enum members, tuple members and
     * deferred values are excluded outright, being separated by something other
     * than the field they share, as is a parent and its immediate child, which
     * is how a two-token key such as `Vlan 10` is written.
     *
     * A warning rather than an error because the grammar is edited in bulk and
     * a half-finished mode is a normal intermediate state. Runs after the whole
     * walk, since the two commands may sit in different files.
     */
    void reportSharedFields() const
    {
        constexpr uint16_t shared = CommandNode::ENUM_CHANGE
                                  | CommandNode::TUPLE_CHANGE
                                  | CommandNode::DEFERRED
                                  | CommandNode::RESOLVER;

        constexpr uint32_t NO_PARENT = ~uint32_t{0};
        std::vector<uint32_t> parent(nodes.size(), NO_PARENT);

        for (size_t i = 0; i < nodes.size(); ++i)
            for (uint32_t c = 0; c < nodes[i].subcmdSiz; ++c)
            {
                const uint32_t child = nodes[i].subcmdOff + c;
                if (child < parent.size()) parent[child] = static_cast<uint32_t>(i);
            }

        auto collides = [&](uint32_t a, uint32_t b)
        {
            for (uint32_t up = a; up != NO_PARENT; up = parent[up])
                if (up == b) return parent[a] != b;
            for (uint32_t up = b; up != NO_PARENT; up = parent[up])
                if (up == a) return parent[b] != a;
            return false;
        };

        std::unordered_map<uint32_t, std::vector<uint32_t>> writers;

        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const CommandNode& n = nodes[i];
            if (!n.hasConfig() || (n.flags & shared)) continue;
            writers[n.regId].push_back(static_cast<uint32_t>(i));
        }

        for (const auto& [id, found] : writers)
        {
            std::vector<uint32_t> clash;
            for (size_t a = 0; a < found.size() && clash.empty(); ++a)
                for (size_t b = a + 1; b < found.size(); ++b)
                    if (collides(found[a], found[b]))
                    {
                        clash = { found[a], found[b] };
                        break;
                    }

            if (clash.empty()) continue;

            const CommandNode probe{ .subcmdOff = 0, .regId = id };

            std::string msg = "cli::grammar: warning: registry "
                + std::to_string(probe.fieldRegistryId()) + " field "
                + std::to_string(probe.enumIndex())
                + " is written twice on one line, and the last one run wins:";

            for (const uint32_t i : clash)
                msg += " '" + std::string(strAt(nodes[i].nameId)) + "'";

            ctx.warn(msg);
        }
    }

    /**
     * @brief True when `n` itself carries the config write (or rescope) a
     * <cr> right after it would need.
     *
     * Usually just hasConfig() or hasTraverse() -- a container rescope ends
     * a line ("interface GigabitEthernet 2" alone, with no further config)
     * exactly as a scalar write does. Two more things bind no field of their
     * own and still count:
     *
     * - A resolver (hasResolver()): it supplies a deferred value by key
     *   rather than writing a field directly, so hasConfig() alone would
     *   miss it -- see hasResolver()'s own doc for why the two are
     *   independent.
     * - The second token of a two-token value (IPv4Prefix, InterfaceKey):
     *   the grammar binds config (or traverse) only to the first token
     *   ("Ethernet"), leaving the second ("<Ethernet>") structurally
     *   config-less even though the two are one logical value together.
     *   Detected the only way available at this layer -- no field-type info
     *   reaches the flattener -- by shape: `n` is its parent's one and only
     *   child, and that parent hasConfig() or hasTraverse(). Nothing in the
     *   grammar puts a real, independent subcommand in that exact position
     *   (a solitary, config-less child of a config- or traverse-bearing
     *   node), so the shape is safe to trust.
     */
    bool endsOnConfig(size_t idx) const
    {
        const CommandNode& n = nodes[idx];
        if (n.hasConfig() || n.hasTraverse() || n.hasResolver()) return true;
        if (parents[idx] == NO_PARENT) return false;

        const CommandNode& parent = nodes[parents[idx]];
        return parent.subcmdSiz == 1 && (parent.hasConfig() || parent.hasTraverse());
    }

    /**
     * @brief Marks every node SUPPORTED or PARTIALLY_SUPPORTED, bottom-up.
     *
     * The token immediately before a <cr> is what has to carry the config
     * write -- reaching one anywhere earlier on the line does not make a
     * later, config-less continuation valid. So each ending is judged where
     * it actually ends: a <cr> child's own parent (this node) must
     * endsOnConfig() for that particular ending to count, and a non-<cr>
     * child is judged by whatever it already resolved to, recursively. A
     * leaf (no children at all) is its own implicit <cr>, so it follows the
     * same rule against itself. A node takes the vote of every ending
     * reachable through it: all valid makes it supported, none valid (and
     * none partial) makes it unsupported, anything mixed makes it partially
     * supported.
     *
     * Runs after every node is emitted, walking the flat array back to
     * front. emitChildren only ever appends -- a node's children always land
     * after it -- so by the time a node is visited here, every child's flag
     * is already final.
     */
    void computeSupport()
    {
        for (size_t ri = nodes.size(); ri-- > 0; )
        {
            CommandNode& n = nodes[ri];

            if (n.subcmdSiz == 0)
            {
                if (endsOnConfig(ri)) n.flags |= CommandNode::SUPPORTED;
                continue;
            }

            bool allSupported = true;
            bool anySupported = false;

            for (uint32_t c = 0; c < n.subcmdSiz; ++c)
            {
                const CommandNode& child = nodes[n.subcmdOff + c];

                bool full, partial;
                if (strAt(child.nameId) == "<cr>")
                {
                    full = endsOnConfig(ri);
                    partial = false;
                }
                else
                {
                    full = child.has(CommandNode::SUPPORTED);
                    partial = child.has(CommandNode::PARTIALLY_SUPPORTED);
                }

                allSupported &= full;
                anySupported |= (full || partial);
            }

            if (allSupported)
                n.flags |= CommandNode::SUPPORTED;
            else if (anySupported)
                n.flags |= CommandNode::PARTIALLY_SUPPORTED;
        }
    }
    // Stores each distinct subtree once: nodes equal in every field and in everything below them become one record.
    void shareSubtrees()
    {
        const size_t total = nodes.size();

        // A port placeholder is renamed per interface type at load, by the index of the node holding it, so everything above one stays unshared.
        std::vector<char> numbered(total, 0);
        for (size_t i = total; i-- > 0; )
        {
            const CommandNode& n = nodes[i];
            bool hit = n.nameId != CommandNode::STR_NONE && portPlaceholderBase(strAt(n.nameId));
            for (uint32_t c = 0; !hit && c < n.subcmdSiz; ++c)
                hit = numbered[n.subcmdOff + c];
            numbered[i] = hit;
        }

        // Children follow their parent, so a back to front sweep has met every child before the node holding it.
        struct Shape
        {
            CommandNode record; // subcmdOff holds a run id until the runs are placed.
            uint32_t expanded;
        };
        std::vector<Shape> shapes;
        std::vector<std::vector<uint32_t>> runs;
        std::unordered_map<std::string, uint32_t> shapeIds;
        std::unordered_map<std::string, uint32_t> runIds;
        std::vector<uint32_t> shapeOf(total, 0);

        auto internRun = [&](std::vector<uint32_t> members)
        {
            std::string key(reinterpret_cast<const char*>(members.data()), members.size() * sizeof(uint32_t));
            auto [it, fresh] = runIds.emplace(std::move(key), static_cast<uint32_t>(runs.size()));
            if (fresh) runs.push_back(std::move(members));
            return it->second;
        };

        for (size_t i = total; i-- > 0; )
        {
            CommandNode rec = nodes[i];
            uint32_t expanded = 1;
            if (rec.subcmdSiz)
            {
                std::vector<uint32_t> members(rec.subcmdSiz);
                for (uint32_t c = 0; c < rec.subcmdSiz; ++c)
                {
                    members[c] = shapeOf[rec.subcmdOff + c];
                    expanded += shapes[members[c]].expanded;
                }
                rec.subcmdOff = internRun(std::move(members));
            }
            else
                rec.subcmdOff = 0;
            rec.expanded = expanded;

            // CommandNode has no padding, so equal bytes are equal records.
            std::string key(reinterpret_cast<const char*>(&rec), sizeof rec);
            if (numbered[i]) key.append(reinterpret_cast<const char*>(&i), sizeof i);

            auto [it, fresh] = shapeIds.emplace(std::move(key), static_cast<uint32_t>(shapes.size()));
            if (fresh) shapes.push_back({rec, expanded});
            shapeOf[i] = it->second;
        }

        // Lay the runs out depth first from the mode roots, each run contiguous so a node still finds its children by offset and count.
        std::vector<CommandNode> packed;
        std::vector<uint32_t> runStart(runs.size(), UINT32_MAX);
        std::vector<uint32_t> pending;

        auto place = [&](auto&& self, uint32_t run) -> void
        {
            if (runStart[run] != UINT32_MAX) return;

            runStart[run] = static_cast<uint32_t>(packed.size());
            for (uint32_t shape : runs[run])
                packed.push_back(shapes[shape].record);

            const uint32_t first = runStart[run];
            for (size_t k = 0; k < runs[run].size(); ++k)
            {
                const CommandNode& n = packed[first + k];
                if (n.subcmdSiz) self(self, n.subcmdOff);
            }
        };

        for (ModeEntryNode& m : modes)
        {
            const uint32_t root = internRun({shapeOf[m.cmdOff]});
            if (root >= runStart.size()) runStart.resize(runs.size(), UINT32_MAX);
            place(place, root);
            m.cmdOff = runStart[root];
        }

        for (CommandNode& n : packed)
            if (n.subcmdSiz) n.subcmdOff = runStart[n.subcmdOff];

        nodes = std::move(packed);
    }
};
}

std::vector<std::byte> flattenDir(const std::string& dir)
{
    return command::compile({dir, {}});
}

Output compile(command::CompileContext& ctx, const std::string& dir)
{
    namespace fs = std::filesystem;

    // Tree records hold 16-bit string ids, so the tree must take the pool's first ids.
    if (ctx.strings.size() != 0)
        throw std::runtime_error("cli::grammar: the tree must compile before anything else interns strings");

    std::error_code ec;
    if (!fs::is_directory(dir, ec))
        throw std::runtime_error("cli::grammar: not a directory: " + dir);

    const std::vector<std::string> paths = command::sourceFiles(dir, command::GRAMMAR_EXT);

    // Deque so growing it never moves an element a command pointer refers to.
    std::deque<::utils::json::JsonNode> docs;
    std::vector<ModeFile> files;
    files.reserve(paths.size());

    std::vector<VarsFile> varsFiles;

    for (const std::string& file : paths)
    {
        const fs::path p(file);
        const std::string stem = p.stem().string();
        const std::string who = p.filename().string();

        ::utils::json::JsonNode& dom = docs.emplace_back(::utils::json::load(file));

        const bool inVarsDir = p.has_parent_path()
            && p.parent_path().filename() == VARIABLES_STEM;
        if (stem == VARIABLES_STEM || inVarsDir)
        {
            if (dom.type != ::utils::json::JsonNode::OBJECT)
                throw std::runtime_error("cli::grammar: '" + who
                    + "' must hold an object");

            varsFiles.push_back({&dom, who});
            continue;
        }

        if (dom.type != ::utils::json::JsonNode::OBJECT)
            throw std::runtime_error("cli::grammar: '" + who
                + "' must hold an object");

        // Neither key means it is not a mode file; one without the other is half-written.
        const ::utils::json::JsonNode* pr = member(dom, KEY_PROMPT);
        const ::utils::json::JsonNode* rg = memberLoose(dom, KEY_REGISTRY);
        const ::utils::json::JsonNode* cmds = member(dom, KEY_COMMANDS);
        if (!pr && !cmds) continue;
        if (!pr || !cmds)
            throw std::runtime_error("cli::grammar: '" + who
                + "' has " + std::string(pr ? KEY_PROMPT : KEY_COMMANDS)
                + " but no " + std::string(pr ? KEY_COMMANDS : KEY_PROMPT));

        if (cmds->type != ::utils::json::JsonNode::ARRAY)
            throw std::runtime_error("cli::grammar: '" + who
                + "' has a non-array " + std::string(KEY_COMMANDS));
        if (pr->type != ::utils::json::JsonNode::STRING)
            throw std::runtime_error("cli::grammar: '" + who
                + "' has a non-string " + std::string(KEY_PROMPT));

        // Keyed by prompt, not filename: that is what getMode looks up.
        ModeFile m;
        m.name = pr->strValue;
        m.commands = cmds;
        m.prompt = pr->strValue;
        m.origin = who;

        // Optional: a mode binding no config fields names no registry.
        if (rg) m.registry = modeRegistryName(*rg, who);

        // Separates modes sharing a prompt; absent when a prompt has only one.
        if (const ::utils::json::JsonNode* v = member(dom, KEY_VARIANT))
        {
            if (v->type != ::utils::json::JsonNode::STRING)
                throw std::runtime_error("cli::grammar: '" + who
                    + "' has a non-string " + std::string(KEY_VARIANT));
            m.variant = v->strValue;
        }

        // A variant dict lets one file contribute several rows sharing its prompt and registry.
        if (isCommandArray(*cmds))
        {
            files.push_back(std::move(m));
            continue;
        }

        if (!m.variant.empty())
            throw std::runtime_error("cli::grammar: '" + who
                + "' names a " + std::string(KEY_VARIANT)
                + " and also wraps its commands in a variant list; use one or the other");

        const ::utils::json::JsonNode& dict = variantModeDict(*cmds, who);
        for (const ::utils::json::JsonNode& branch : dict.children)
        {
            if (!isCommandArray(branch))
                throw std::runtime_error("cli::grammar: variant '"
                    + branch.name + "' of '" + who
                    + "' must hold commands; variants cannot nest");

            ModeFile mv = m;
            mv.variant = branch.name;
            mv.commands = &branch;
            files.push_back(std::move(mv));
        }
    }

    if (files.empty())
        throw std::runtime_error("cli::grammar: no mode files under " + dir);

    // A duplicate prompt+variant makes the later row unreachable, since findMode returns the first.
    std::unordered_map<std::string, std::string> seen;
    for (const ModeFile& m : files)
    {
        std::string key = m.name + '\0' + m.variant;
        auto [it, fresh] = seen.emplace(std::move(key), m.origin);
        if (!fresh)
            throw std::runtime_error("cli::grammar: '" + m.origin
                + "' and '" + it->second + "' share prompt '" + m.name + "'"
                + (m.variant.empty()
                    ? " and neither names a " + std::string(KEY_VARIANT)
                    : " and variant '" + m.variant + "'"));
    }

    Output out;
    TreeEmitter em(ctx, out, varsFiles);

    for (const ModeFile& m : files)
        em.addEntry(m.name, m.variant, *m.commands, m.registry, m.prompt);

    em.checkDeferKeys();
    em.reportSharedFields();
    em.computeSupport();
    em.shareSubtrees();

    if (out.modes.size() > UINT32_MAX)
        throw std::runtime_error("cli::grammar: mode count exceeds uint32");

    out.sourceHash = command::hashDir(dir, command::GRAMMAR_EXT);
    return out;
}
}
