#include <json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifndef USE_SERIAL
#define USE_SERIAL 0
#endif

#if USE_SERIAL
#define CLIENT_TYPE SerialManager
#define CONNECTION1 "/dev/ttyUSB0"
#define CONNECTION2 9600
#include <SerialManager.hpp>
#else
#define CLIENT_TYPE TelnetClient
#define CONNECTION1 "127.0.0.1"
#define CONNECTION2 5015
#include <TelnetManager.hpp>
#endif

using json = nlohmann::json;

namespace
{

constexpr const char* KEY_NAME            = "name";
constexpr const char* KEY_DESCRIPTION     = "description";
constexpr const char* KEY_SUBCOMMANDS     = "subcommands";
constexpr const char* KEY_PROPERTIES      = "properties";
constexpr const char* KEY_RECURSE_EXCLUDE = "recurse_exclude";
constexpr const char* KEY_RECURSE_INCLUDE = "recurse_include";

constexpr const char* KEY_PROMPT   = "prompt";
constexpr const char* KEY_REGISTRY = "registry";
constexpr const char* KEY_COMMANDS = "commands";
constexpr const char* KEY_VARIANT  = "variant";
constexpr const char* KEY_VARIABLES = "VARIABLES";

constexpr const char* CARRIAGE_RETURN = "<cr>";

// The output-modifier pipe. Every command that produces output offers it, and
// the subtree behind it (begin/include/exclude/section...) is the same one
// everywhere, so walking it would re-query an identical branch at thousands of
// sites. Treated as a terminal instead: emitted, never recursed into.
constexpr const char* PIPE = "|";

bool verbose = false;

const std::vector<std::string> PRESERVED_KEYS{
    "config", "mode", "enum", "args", "deferred", "resolver", "action", "support",
};

const std::vector<std::string> WRITABLE_PROPERTIES{
    "negate", "negate_all", "negate_hide", "negate_show",
};

bool isPreservedKey(const std::string& k)
{
    return std::find(PRESERVED_KEYS.begin(), PRESERVED_KEYS.end(), k) != PRESERVED_KEYS.end();
}

std::string trim(const std::string& str)
{
    std::string printable;
    for (char c : str)
        if (static_cast<unsigned char>(c) >= 32 && static_cast<unsigned char>(c) <= 126)
            printable.push_back(c);

    size_t first = printable.find_first_not_of(" \t");
    if (first == std::string::npos) return "";
    size_t last = printable.find_last_not_of(" \t\r\n");
    return printable.substr(first, last - first + 1);
}

bool isDecimal(const std::string& s)
{
    if (s.empty()) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

bool startsWith(const std::string& s, const std::string& p)
{
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

const std::unordered_set<std::string>& valuePatterns()
{
    static const std::unordered_set<std::string> patterns{
        "A.B.C.D", "A.B.C.D/nn", "A.B.C.D/M",
        "X:X:X:X::X", "X:X:X:X::X/<0-128>",
        "Hostname or A.B.C.D",
        "H.H.H", "H.H...", "WORD", "WORDS", "LINE",
        "N", "N.H", "N-N.H", "Hex-string", "Start-End",
        "hh:mm", "hh:mm:ss", "DAY", "MONTH",
        "OUI:VPN-Index", "XX.XXXX. ... .XXX.XX",
        ":Host or :A.B.C.D",
    };
    return patterns;
}

const std::vector<std::pair<std::string, std::vector<std::string>>>& presets()
{
    static const std::vector<std::pair<std::string, std::vector<std::string>>> table{
        {"<interface>", {"ethernet", "loopback"}},
    };
    return table;
}

std::string toLower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string matchPreset(const std::unordered_set<std::string>& offered)
{
    for (const auto& [name, members] : presets())
    {
        bool all = true;
        for (const std::string& member : members)
        {
            bool found = false;
            for (const std::string& n : offered)
                if (toLower(n).rfind(member, 0) == 0) { found = true; break; }

            if (!found) { all = false; break; }
        }
        if (all) return name;
    }
    return "";
}

bool isCarriageReturnLine(const std::string& line)
{
    const std::string cr = CARRIAGE_RETURN;
    if (!startsWith(line, cr)) return false;
    return line.size() == cr.size() || line[cr.size()] == ' ';
}

bool isValueToken(const std::string& name)
{
    if (name.empty()) return false;
    if (name == CARRIAGE_RETURN) return false;

    if (name.front() == '<' && name.back() == '>')
        return name.size() > 2 && (isDecimal(std::string(1, name[1])) || name[1] == '-');

    return valuePatterns().count(name) > 0;
}

bool isVariableRef(const std::string& name)
{
    if (name.size() <= 2) return false;
    if (name.front() != '<' || name.back() != '>') return false;
    if (name == CARRIAGE_RETURN) return false;
    return !(isDecimal(std::string(1, name[1])) || name[1] == '-');
}

std::string sampleFor(const std::string& pattern)
{
    static const std::unordered_map<std::string, std::string> samples{
        {"A.B.C.D", "1.1.1.1"},
        {"A.B.C.D/nn", "1.1.1.1/24"},
        {"X:X:X:X::X", "fe80::1"},
        {"X:X:X:X::X/<0-128>", "fe80::1/64"},
        {"Hostname or A.B.C.D", "buh"},
        {"A.B.C.D/M", "1.1.1.1/24"},
        {":Host or :A.B.C.D", ":1.1.1.1"},
        {"H.H.H", "1111.2222.3333"},
        {"H.H...", "1111.1111.1111"},
        {"WORD", "test"},
        {"WORDS", "test"},
        {"N.H", "10.1"},
        {"N-N.H", "10-10.0"},
        {"N", "10"},
        {"Hex-string", "ff"},
        {"hh:mm", "14:30"},
        {"hh:mm:ss", "14:30:10"},
        {"DAY", "monday"},
        {"MONTH", "jan"},
        {"Start-End", "10-1"},
        {"OUI:VPN-Index", "111111:111111"},
        {"<1.0-XX.YY>", "1.0"},          // asdot AS number, low end of the range
        {"XX.XXXX. ... .XXX.XX", "1.1"}, // ISO/NSAP address
        {"<interface>", "eth 0/1"},
    };

    auto it = samples.find(pattern);
    if (it != samples.end()) return it->second;

    if (pattern.size() > 2 && pattern.front() == '<' && pattern.back() == '>')
    {
        const std::string body = pattern.substr(1, pattern.size() - 2);
        size_t dash = body.find('-', body.empty() ? 0 : 1);
        if (dash != std::string::npos)
        {
            const std::string low = body.substr(0, dash);
            if (!low.empty() && (isDecimal(low) || (low[0] == '-' && isDecimal(low.substr(1)))))
                return low;
        }
    }

    if (pattern == "LINE") return "";

    return "";
}

class Session
{
public:
    explicit Session(CLIENT_TYPE& client) : client(client) {}

    void prepare()
    {
        for (const char* cmd : {"terminal length 0", "terminal width 512"})
            client.sendCommand(std::string("\x15") + cmd);
    }

    std::vector<std::string> help(const std::string& prefix)
    {
        const std::string query = prefix.empty() ? "?" : prefix + " ?";

        std::string response = client.sendCommand("\x15" + query, true,
                                                 std::chrono::milliseconds(15),
                                                 std::chrono::milliseconds(2500),
                                                 std::chrono::milliseconds(0));

        int guard = 0;
        while (response.find("--More--") != std::string::npos && guard++ < 64)
            response += client.sendCommand(" ", true,
                                          std::chrono::milliseconds(15),
                                          std::chrono::milliseconds(2500),
                                          std::chrono::milliseconds(0));

        ++queries;
        return splitHelp(response, query);
    }

    size_t queryCount() const { return queries; }

private:
    static std::vector<std::string> splitHelp(const std::string& response,
                                              const std::string& query)
    {
        std::vector<std::string> lines;
        std::istringstream stream(response);
        std::string raw;
        bool sawCr = false;

        while (std::getline(stream, raw, '\n'))
        {
            const std::string line = trim(raw);
            if (line.empty()) continue;

            if (isCarriageReturnLine(line))
            {
                if (!sawCr)
                {
                    sawCr = true;
                    lines.push_back(CARRIAGE_RETURN);
                }
                continue;
            }

            if (line == query || startsWith(query, line)) continue;
            if (line.find("--More--") != std::string::npos) continue;
            if (line.front() == '%') continue;               // "% Unknown command"
            if (line.find('^') != std::string::npos && line.find(' ') == std::string::npos)
                continue;                                     // caret pointing at an error
            if (line.back() == '#' || line.back() == '>') continue;  // prompt

            if (!startsWith(raw, " ")) continue;

            lines.push_back(line);
        }
        return lines;
    }

    CLIENT_TYPE& client;
    size_t queries = 0;
};

json parseHelpLine(const std::string& line)
{
    std::string name;
    std::string description;

    size_t i = 0;
    while (i < line.size() && line[i] != ' ') { name.push_back(line[i]); ++i; }

    while (i + 1 < line.size() && line[i] == ' ' && line[i + 1] != ' ')
    {
        name.push_back(' ');
        ++i;
        while (i < line.size() && line[i] != ' ') { name.push_back(line[i]); ++i; }
    }

    while (i < line.size() && line[i] == ' ') ++i;
    description = line.substr(std::min(i, line.size()));

    json out;
    out[KEY_NAME] = trim(name);
    out[KEY_DESCRIPTION] = trim(description);
    return out;
}

struct Anchor
{
    std::string path;
    int ordinal;

    bool operator<(const Anchor& o) const
    {
        return path == o.path ? ordinal < o.ordinal : path < o.path;
    }
};

struct PreservedNode
{
    json keys = json::object();       // Only the keys this tool must not write.
    std::vector<std::string> props;   // Properties outside WRITABLE_PROPERTIES.
};

class PreservedIndex
{
public:
    void scan(const json& commands) { walk(commands, ""); }

    const PreservedNode* find(const Anchor& a) const
    {
        if (std::find_if(collisions.begin(), collisions.end(),
                [&a](const Anchor& c) { return !(c < a) && !(a < c); }) != collisions.end())
            return nullptr;

        auto it = table.find(a);
        return it == table.end() ? nullptr : &it->second;
    }

    std::vector<Anchor> unclaimed(const std::set<Anchor>& claimed) const
    {
        std::vector<Anchor> out;
        for (const auto& [anchor, _] : table)
            if (!claimed.count(anchor)) out.push_back(anchor);
        return out;
    }

    size_t size() const { return table.size(); }

    const std::vector<Anchor>& ambiguous() const { return collisions; }

private:
    void walk(const json& arr, const std::string& path)
    {
        if (!arr.is_array()) return;

        std::unordered_map<std::string, int> seen;
        for (const json& node : arr)
        {
            if (!node.is_object() || !node.contains(KEY_NAME)) continue;

            const std::string name = node[KEY_NAME].get<std::string>();
            const int ordinal = seen[name]++;
            const std::string here = path + "/" + name;

            PreservedNode keep;
            for (const auto& [key, value] : node.items())
                if (isPreservedKey(key)) keep.keys[key] = value;

            if (node.contains(KEY_RECURSE_EXCLUDE))
                keep.keys[KEY_RECURSE_EXCLUDE] = node[KEY_RECURSE_EXCLUDE];

            if (node.contains(KEY_RECURSE_INCLUDE))
                keep.keys[KEY_RECURSE_INCLUDE] = node[KEY_RECURSE_INCLUDE];

            if (node.contains(KEY_PROPERTIES) && node[KEY_PROPERTIES].is_array())
                for (const json& p : node[KEY_PROPERTIES])
                {
                    const std::string prop = p.get<std::string>();
                    if (std::find(WRITABLE_PROPERTIES.begin(), WRITABLE_PROPERTIES.end(), prop)
                        == WRITABLE_PROPERTIES.end())
                        keep.props.push_back(prop);
                }

            if (!keep.keys.empty() || !keep.props.empty())
            {
                auto [it, fresh] = table.emplace(Anchor{here, ordinal}, std::move(keep));
                if (!fresh) collisions.push_back(Anchor{here, ordinal});
            }

            if (node.contains(KEY_SUBCOMMANDS))
                walk(node[KEY_SUBCOMMANDS], here);
        }
    }

    std::map<Anchor, PreservedNode> table;
    std::vector<Anchor> collisions;
};

class Walker
{
public:
    Walker(Session& session, const PreservedIndex& preserved, int maxDepth,
           size_t minGroup, bool detectGroups, std::vector<std::string> skips)
        : session(session), preserved(preserved), maxDepth(maxDepth),
          minGroup(minGroup), detectGroups(detectGroups), skips(std::move(skips)) {}

    json walk(const std::string& prefix, const std::string& path, int depth)
    {
        repeatSet = false;

        if (depth >= maxDepth)
        {
            trace(depth, "depth-cap", prefix, "");
            return json::array();
        }

        trace(depth, "query", prefix, "");
        std::vector<std::string> lines = session.help(prefix);
        if (lines.empty())
        {
            trace(depth, "empty", prefix, "");
            return json::array();
        }

        std::unordered_set<std::string> offered;
        for (const std::string& line : lines)
        {
            const std::string n = parseHelpLine(line)[KEY_NAME].get<std::string>();
            if (!n.empty()) offered.insert(n);
        }

        for (const auto& seen : ancestors)
            if (seen == offered)
            {
                trace(depth, "repeat-stop", prefix,
                      std::to_string(offered.size()) + " offered");
                return json::array();
            }

        // A flag group re-offers its remaining members after each pick, so a
        // plain walk explores every ordering: n! paths for n flags. Detect the
        // group once, emit it flat as the grammar spells it, and do not
        // descend into the permutations.
        const std::string preset = matchPreset(offered);
        if (!preset.empty())
        {
            trace(depth, "preset", prefix, preset);

            const std::string here = path + "/" + preset;
            const std::string sample = sampleFor(preset);

            json node = json::object();
            node[KEY_NAME] = preset;
            node[KEY_DESCRIPTION] = "";

            json kids = walk(prefix.empty() ? sample : prefix + " " + sample,
                             here, depth + 1);
            if (!kids.empty()) node[KEY_SUBCOMMANDS] = kids;

            return json::array({reattach(node, Anchor{here, 0})});
        }

        std::map<std::string, std::vector<std::string>> excludes;
        if (isPermutationGroup(prefix, offered, excludes))
        {
            trace(depth, "flag-group", prefix,
                  std::to_string(excludes.size()) + " members, flattened");
            repeatSet = true;
            return flattenGroup(lines, prefix, path, offered, excludes, excludes.size());
        }

        trace(depth, "offered", prefix, std::to_string(offered.size()) + " items");
        ancestors.push_back(offered);

        json out = json::array();
        std::unordered_map<std::string, int> seen;

        for (const std::string& line : lines)
        {
            json node = parseHelpLine(line);
            const std::string name = node[KEY_NAME].get<std::string>();
            if (name.empty()) continue;

            const std::string full = prefix.empty() ? name : prefix + " " + name;
            if (isSkipped(full))
            {
                trace(depth, "skipped", full, "");
                continue;
            }

            const int ordinal = seen[name]++;
            const std::string here = path + "/" + name;

            if (name == CARRIAGE_RETURN)
            {
                out.push_back(reattach(node, Anchor{here, ordinal}));
                continue;
            }

            if (name == PIPE)
            {
                trace(depth, "finish", prefix, name);
                out.push_back(reattach(node, Anchor{here, ordinal}));
                continue;
            }

            if (isVariableRef(name))
            {
                out.push_back(reattach(node, Anchor{here, ordinal}));
                continue;
            }

            std::string next = name;
            if (isValueToken(name))
            {
                next = sampleFor(name);
                if (next.empty())
                {
                    out.push_back(reattach(node, Anchor{here, ordinal}));
                    continue;
                }
            }

            json kids = walk(prefix.empty() ? next : prefix + " " + next, here, depth + 1);
            if (!kids.empty())
            {
                node[KEY_SUBCOMMANDS] = kids;

                // "recursive" describes the set, so it is marked on the parent
                // of the repeatable children -- this node.
                if (repeatSet)
                {
                    if (!node.contains(KEY_PROPERTIES))
                        node[KEY_PROPERTIES] = json::array();
                    node[KEY_PROPERTIES].push_back("recursive");
                }
            }
            repeatSet = false;

            out.push_back(reattach(node, Anchor{here, ordinal}));
        }

        ancestors.pop_back();
        return out;
    }

    const std::set<Anchor>& claimedAnchors() const { return claimed; }

    // True when the outermost walk returned a repeat set. Its "recursive"
    // belongs on the parent, which at the root is whatever command leads into
    // this mode -- a node outside this file.
    bool lastWasRepeatSet() const { return repeatSet; }

    // A command line is skipped when any blacklist entry is a prefix of it, so
    // one entry covers a command and everything under it. Matching is on whole
    // tokens: "show ip" skips "show ip route" but never "show iproute".
    bool isSkipped(const std::string& full) const
    {
        for (const std::string& entry : skips)
        {
            if (!startsWith(full, entry)) continue;
            if (full.size() == entry.size() || full[entry.size()] == ' ') return true;
        }
        return false;
    }

private:
    json reattach(json node, const Anchor& anchor)
    {
        const PreservedNode* keep = preserved.find(anchor);
        if (!keep) return node;

        claimed.insert(anchor);

        for (const auto& [key, value] : keep->keys.items())
            node[key] = value;

        for (const std::string& prop : keep->props)
        {
            if (!node.contains(KEY_PROPERTIES)) node[KEY_PROPERTIES] = json::array();
            node[KEY_PROPERTIES].push_back(prop);
        }
        return node;
    }

    // A repeatable flag group, seen through "?" alone, is a level whose members
    // each re-offer a strict subset of that same level and never anything new.
    // Order then cannot matter, so the n! orderings are all the same command.
    // Members need not drop only themselves: "all" subsumes its siblings, and
    // a member paired with a mutually exclusive one drops that too -- what
    // matters is that the set only ever shrinks.
    //
    // Every member is probed, and the probes double as the source for each
    // member's recurse_exclude, so this costs n queries and saves O(n!).
    bool isPermutationGroup(const std::string& prefix,
                            const std::unordered_set<std::string>& offered,
                            std::map<std::string, std::vector<std::string>>& excludes)
    {
        if (!detectGroups) return false;

        // A level that takes an argument is not a keyword set. But a value
        // pattern is only an argument when the device offers it as the level's
        // own choice: "N" and "WORD" are also literal keywords elsewhere (EEM
        // "class N" is Class N, not a number), and one such name must not veto
        // a level of plain keywords around it. An argument stands alone or
        // among a handful of alternatives, so judge it by share of the level.
        std::vector<std::string> members;
        std::vector<std::string> valueShaped;
        for (const std::string& n : offered)
        {
            if (n == CARRIAGE_RETURN) continue;
            if (n == PIPE) continue;                                // terminal, never permuted
            if (isSkipped(prefix.empty() ? n : prefix + " " + n)) continue;
            if (isVariableRef(n)) { trace(0, "value-token", prefix, "\"" + n + "\""); return false; }
            if (isValueToken(n)) { valueShaped.push_back(n); continue; }
            members.push_back(n);
        }

        if (!valueShaped.empty() && valueShaped.size() * 4 >= members.size())
        {
            trace(0, "value-token", prefix, "\"" + valueShaped.front() + "\"");
            return false;
        }

        // Kept as ordinary members: the level is keyword-shaped, so these are
        // literal keywords that merely collide with a value pattern's name.
        members.insert(members.end(), valueShaped.begin(), valueShaped.end());

        // Below this an ordinary nested tree is just as likely, and the
        // factorial cost being avoided is still small.
        if (members.size() < minGroup) { trace(0, "too-small", prefix, std::to_string(members.size()) + " members"); return false; }

        std::sort(members.begin(), members.end());

        const std::unordered_set<std::string> pool(members.begin(), members.end());
        std::map<std::string, std::vector<std::string>> found;
        size_t shrinking = 0;

        std::map<std::string, std::unordered_set<std::string>> offeredBy;
        std::unordered_map<std::string, size_t> outsiderCount;
        std::unordered_set<std::string> argumentMembers;

        for (const std::string& pick : members)
        {
            const std::string q = prefix.empty() ? pick : prefix + " " + pick;

            std::unordered_set<std::string> got;
            for (const std::string& line : session.help(q))
            {
                const std::string n = parseHelpLine(line)[KEY_NAME].get<std::string>();
                if (n.empty() || n == CARRIAGE_RETURN) continue;
                if (n == PIPE) continue;                // terminal, never permuted
                got.insert(n);
            }

            // A member that still offers itself is genuinely repeatable, which
            // is recursion of a different kind; leave it to the normal walk.
            if (got.count(pick)) return false;

            // A member that opens an argument ends the set: it offers its own
            // value, not the level's remaining flags, so it neither carries the
            // shared tail nor counts against it. EEM "class range" is this --
            // it takes Start-End and stops.
            bool takesArgument = false;
            for (const std::string& n : got)
                if (isValueToken(n) || isVariableRef(n)) takesArgument = true;

            if (takesArgument)
            {
                argumentMembers.insert(pick);
                offeredBy[pick] = std::move(got);
                continue;
            }

            for (const std::string& n : got)
                if (!pool.count(n)) ++outsiderCount[n];

            offeredBy[pick] = std::move(got);
        }

        // A token every member offers but the level does not is the tail of the
        // command, not a subtree: "detailed" and the output modifiers stay
        // available no matter which flags have been picked. One that only some
        // members offer is a real subtree hanging off those, so this is not a
        // flat group.
        const size_t tailCarriers = members.size() - argumentMembers.size();

        std::unordered_set<std::string> tail;
        for (const auto& [name, count] : outsiderCount)
        {
            if (count == tailCarriers) { tail.insert(name); continue; }

            trace(0, "not-a-group", prefix,
                  "\"" + name + "\" offered by " + std::to_string(count) + " of " +
                  std::to_string(tailCarriers) + " members, so it is a subtree");
            return false;
        }

        for (const std::string& pick : members)
        {
            const std::unordered_set<std::string>& got = offeredBy[pick];

            std::vector<std::string> gone;
            for (const std::string& n : members)
                if (!got.count(n)) gone.push_back(n);

            found[pick] = gone;

            if (argumentMembers.count(pick)) { ++shrinking; continue; }

            size_t fromLevel = 0;
            for (const std::string& n : got)
                if (!tail.count(n)) ++fromLevel;

            if (fromLevel < members.size()) ++shrinking;
        }

        // Guard against a level whose members all happen to be leaves.
        if (shrinking < members.size()) return false;

        // A level where every member drops every other is a pick-one
        // alternation (destination filesystems: tftp:, flash:, disk0:), not a
        // repeat set. It shrinks monotonically just the same, so only this
        // tells the two apart -- and marking it recursive would invite a
        // second pick that the device never offers.
        size_t terminal = 0;
        for (const std::string& m : members)
            if (found[m].size() >= members.size() - 1) ++terminal;

        if (terminal == members.size())
        {
            trace(0, "alternation", prefix,
                  std::to_string(members.size()) + " mutually exclusive members");
            return false;
        }

        excludes = std::move(found);
        return true;
    }

    // One flat level, spelled the way the grammar spells a repeat set:
    //
    //   - "recursive" goes on the PARENT, not on the members -- the runtime
    //     reads it off the set (TraversalContext::isRepeatable). The caller
    //     marks it; see repeatSet below.
    //   - a member is spent automatically once used, so a member does NOT
    //     need to exclude itself. Only siblings it drops are listed.
    //   - a member that leaves nothing of the set behind gets the
    //     recurse_exclude_all property instead of a CSV naming every sibling.
    //   - a member every other member drops gets recurse_hide: it can open the
    //     set but never follow a sibling, which is exactly what that property
    //     means (repeatOptions drops it as soon as f.used != 0). Naming it in
    //     every sibling's CSV would say the same thing n times.
    //   - each member carries its own <cr>: the re-offer includes one, and
    //     rejoinsRepeatSet requires the member to be able to terminate.
    json flattenGroup(const std::vector<std::string>& lines,
                      const std::string& prefix,
                      const std::string& path,
                      const std::unordered_set<std::string>& offered,
                      const std::map<std::string, std::vector<std::string>>& excludes,
                      size_t memberCount)
    {
        // A member that every other member excludes is unreachable once any
        // sibling is used -- that is recurse_hide, not n separate CSV entries.
        std::set<std::string> hidden;
        for (const auto& [name, _] : excludes)
        {
            size_t droppedBy = 0;
            for (const auto& [other, gone] : excludes)
            {
                if (other == name) continue;
                if (std::find(gone.begin(), gone.end(), name) != gone.end()) ++droppedBy;
            }
            if (memberCount > 1 && droppedBy == memberCount - 1) hidden.insert(name);
        }

        // A member excluding every sibling that is still reachable after it
        // ends the set outright. Members already hidden do not count against
        // it: they were unreachable regardless of this member.
        std::set<std::string> endsSet;
        for (const auto& [name, gone] : excludes)
        {
            size_t survivors = 0;
            for (const auto& [other, _] : excludes)
            {
                if (other == name) continue;              // spent on use
                if (hidden.count(other)) continue;        // hidden anyway
                if (std::find(gone.begin(), gone.end(), other) == gone.end()) ++survivors;
            }
            if (survivors == 0) endsSet.insert(name);
        }

        json out = json::array();
        std::unordered_map<std::string, int> seen;

        const bool hasCr = offered.count(CARRIAGE_RETURN) > 0;

        for (const std::string& line : lines)
        {
            json node = parseHelpLine(line);
            const std::string name = node[KEY_NAME].get<std::string>();
            if (name.empty()) continue;

            const std::string full = prefix.empty() ? name : prefix + " " + name;
            if (isSkipped(full))
            {
                trace(0, "skipped", full, "");
                continue;
            }

            const int ordinal = seen[name]++;
            const std::string here = path + "/" + name;

            if (name == CARRIAGE_RETURN || name == PIPE)
            {
                out.push_back(reattach(node, Anchor{here, ordinal}));
                continue;
            }

            json props = json::array();
            if (hidden.count(name)) props.push_back("recurse_hide");

            if (endsSet.count(name))
            {
                props.push_back("recurse_exclude_all");
            }
            else
            {
                std::vector<std::string> drops;
                auto it = excludes.find(name);
                if (it != excludes.end())
                    for (const std::string& gone : it->second)
                    {
                        if (gone == name) continue;     // spent on use already
                        if (hidden.count(gone)) continue;  // recurse_hide covers it
                        drops.push_back(gone);
                    }

                if (!drops.empty())
                {
                    std::string csv;
                    for (const std::string& gone : drops)
                    {
                        if (!csv.empty()) csv += ",";
                        csv += gone;
                    }
                    node[KEY_RECURSE_EXCLUDE] = csv;
                }
            }

            if (!props.empty()) node[KEY_PROPERTIES] = props;

            if (hasCr)
            {
                json cr = json::object();
                cr[KEY_NAME] = CARRIAGE_RETURN;
                cr[KEY_DESCRIPTION] = "";
                node[KEY_SUBCOMMANDS] = json::array({cr});
            }

            out.push_back(reattach(node, Anchor{here, ordinal}));
        }
        return out;
    }

    static void trace(int depth, const char* what,
                      const std::string& prefix, const std::string& extra)
    {
        if (!verbose) return;
        std::cout << "  [" << depth << "] " << what
                  << " \"" << prefix << "\"";
        if (!extra.empty()) std::cout << "  (" << extra << ")";
        std::cout << std::endl;
    }

    Session& session;
    const PreservedIndex& preserved;
    int maxDepth;
    size_t minGroup;
    bool detectGroups;
    std::vector<std::string> skips;
    bool repeatSet = false;   // set by walk() when its children form a repeat set
    std::vector<std::unordered_set<std::string>> ancestors;
    std::set<Anchor> claimed;
};

void extractNegation(json& node, Session& session, const std::string& prefix)
{
    if (!node.contains(KEY_SUBCOMMANDS) || !node[KEY_SUBCOMMANDS].is_array()) return;
    if (!node.contains(KEY_NAME)) return;

    const std::string name = node[KEY_NAME].get<std::string>();
    if (name == CARRIAGE_RETURN) return;
    if (name == PIPE) return;

    std::string step = name;
    if (isValueToken(name))
    {
        step = sampleFor(name);
        if (step.empty()) return;
    }
    if (isVariableRef(name)) return;

    const std::string here = prefix.empty() ? step : prefix + " " + step;

    std::vector<std::string> negLines = session.help("no " + here);
    if (negLines.empty()) return;

    std::unordered_set<std::string> normal;
    bool normalHasCr = false;
    for (const json& sub : node[KEY_SUBCOMMANDS])
    {
        if (!sub.contains(KEY_NAME)) continue;
        const std::string sn = sub[KEY_NAME].get<std::string>();
        normal.insert(sn);
        if (sn == CARRIAGE_RETURN) normalHasCr = true;
    }

    std::unordered_set<std::string> negated;
    for (const std::string& line : negLines)
        negated.insert(parseHelpLine(line)[KEY_NAME].get<std::string>());

    const bool negHasCr = negated.count(CARRIAGE_RETURN) > 0;
    const bool negCrOnly = negHasCr && negated.size() == 1;

    auto addProperty = [&node](const char* prop) {
        if (!node.contains(KEY_PROPERTIES)) node[KEY_PROPERTIES] = json::array();
        for (const json& p : node[KEY_PROPERTIES])
            if (p.get<std::string>() == prop) return;
        node[KEY_PROPERTIES].push_back(prop);
    };

    if (negCrOnly && !normal.empty() && !(normal.size() == 1 && normalHasCr))
    {
        addProperty("negate_all");
    }
    else if (negHasCr && !normalHasCr)
    {
        addProperty("negate");
    }

    if (negCrOnly) return;

    for (json& sub : node[KEY_SUBCOMMANDS])
    {
        if (!sub.contains(KEY_NAME)) continue;
        const std::string sn = sub[KEY_NAME].get<std::string>();
        if (sn == CARRIAGE_RETURN) continue;

        if (isVariableRef(sn)) continue;

        if (!negated.count(sn))
        {
            if (!sub.contains(KEY_PROPERTIES)) sub[KEY_PROPERTIES] = json::array();
            bool already = false;
            for (const json& p : sub[KEY_PROPERTIES])
                if (p.get<std::string>() == "negate_hide") already = true;
            if (!already) sub[KEY_PROPERTIES].push_back("negate_hide");
        }
    }

    for (json& sub : node[KEY_SUBCOMMANDS])
        extractNegation(sub, session, here);
}


std::string shapeOf(const json& arr)
{
    if (!arr.is_array()) return "";

    std::vector<std::string> parts;
    for (const json& node : arr)
    {
        if (!node.is_object() || !node.contains(KEY_NAME)) continue;

        std::string one = node[KEY_NAME].get<std::string>();
        one += "\x1f";
        if (node.contains(KEY_DESCRIPTION))
            one += node[KEY_DESCRIPTION].get<std::string>();

        if (node.contains(KEY_SUBCOMMANDS))
        {
            one += "\x1e{";
            one += shapeOf(node[KEY_SUBCOMMANDS]);
            one += "}";
        }
        parts.push_back(one);
    }
    std::sort(parts.begin(), parts.end());

    std::string out;
    for (const std::string& p : parts) { out += p; out += "\x1d"; }
    return out;
}

struct Candidate
{
    std::string shape;
    std::vector<std::string> sites;  // Paths whose subcommands match.
    json sample;                     // One copy, to show and to define.
    size_t members = 0;
};

void collectCandidates(json& node, const std::string& path,
                       std::unordered_map<std::string, Candidate>& out)
{
    if (!node.contains(KEY_SUBCOMMANDS) || !node[KEY_SUBCOMMANDS].is_array()) return;

    json& kids = node[KEY_SUBCOMMANDS];

    bool holdsRef = false;
    for (const json& kid : kids)
        if (kid.contains(KEY_NAME) && isVariableRef(kid[KEY_NAME].get<std::string>()))
            holdsRef = true;

    size_t realMembers = 0;
    for (const json& kid : kids)
        if (kid.contains(KEY_NAME) && kid[KEY_NAME].get<std::string>() != CARRIAGE_RETURN)
            ++realMembers;

    if (!holdsRef && realMembers >= 2)
    {
        const std::string shape = shapeOf(kids);
        if (!shape.empty())
        {
            Candidate& c = out[shape];
            if (c.sites.empty()) { c.shape = shape; c.sample = kids; c.members = realMembers; }
            c.sites.push_back(path);
        }
    }

    for (json& kid : kids)
    {
        if (!kid.contains(KEY_NAME)) continue;
        collectCandidates(kid, path + "/" + kid[KEY_NAME].get<std::string>(), out);
    }
}

size_t applyVariable(json& node, const std::string& shape, const std::string& varName)
{
    size_t replaced = 0;
    if (!node.contains(KEY_SUBCOMMANDS) || !node[KEY_SUBCOMMANDS].is_array()) return 0;

    if (shapeOf(node[KEY_SUBCOMMANDS]) == shape)
    {
        json ref = json::object();
        ref[KEY_NAME] = "<" + varName + ">";
        ref[KEY_DESCRIPTION] = "";

        json wrapper = json::array();
        wrapper.push_back(ref);
        node[KEY_SUBCOMMANDS] = wrapper;
        return 1;
    }

    for (json& kid : node[KEY_SUBCOMMANDS])
        replaced += applyVariable(kid, shape, varName);

    return replaced;
}

std::string promptForName(const Candidate& c, size_t index, size_t total)
{
    std::cout << "\n  ---------------------------------------------------------------\n";
    std::cout << "  Variable candidate " << index << " of " << total << "\n";
    std::cout << "  " << c.members << " members, repeated at " << c.sites.size() << " sites:\n";

    for (size_t i = 0; i < c.sites.size() && i < 8; ++i)
        std::cout << "      " << c.sites[i] << "\n";
    if (c.sites.size() > 8)
        std::cout << "      ... and " << (c.sites.size() - 8) << " more\n";

    std::cout << "  members: ";
    size_t shown = 0;
    for (const json& m : c.sample)
    {
        if (!m.contains(KEY_NAME)) continue;
        if (shown++) std::cout << ", ";
        if (shown > 12) { std::cout << "..."; break; }
        std::cout << m[KEY_NAME].get<std::string>();
    }
    while (true)
    {
        std::cout << "\n\n  Name for this variable (blank to skip): ";
        std::cout.flush();

        std::string answer;
        if (!std::getline(std::cin, answer)) return "";

        const std::string name = trim(answer);
        if (name.empty()) return "";

        if (isDecimal(std::string(1, name.front())) || name.front() == '-')
        {
            std::cout << "  '" << name << "' would be written as <" << name
                      << ">, which reads as a number range rather than a name."
                         " Start it with a letter.";
            continue;
        }

        if (name.find_first_of("<> \t/") != std::string::npos)
        {
            std::cout << "  '" << name << "' cannot contain <, >, /, or spaces.";
            continue;
        }

        return name;
    }
}

// One command prefix per line. Blank lines and # comments are ignored. A
// missing file is fatal: silently walking a command the list was meant to keep
// away from the device is worse than not running at all.
std::vector<std::string> loadSkips(const std::filesystem::path& p)
{
    std::ifstream in(p);
    if (!in)
    {
        std::cerr << "Error: cannot open skip file " << p << ".\n";
        std::exit(1);
    }

    std::vector<std::string> skips;
    std::string raw;
    while (std::getline(in, raw))
    {
        const size_t hash = raw.find('#');
        if (hash != std::string::npos) raw.erase(hash);

        const std::string entry = trim(raw);
        if (!entry.empty()) skips.push_back(entry);
    }
    return skips;
}

json loadJson(const std::filesystem::path& p)
{
    std::ifstream in(p);
    if (!in) return json::object();

    json doc;
    try { in >> doc; }
    catch (const std::exception& e)
    {
        std::cerr << "  cannot parse " << p << ": " << e.what() << "\n";
        return json::object();
    }
    return doc;
}

void writeJson(const std::filesystem::path& p, const json& doc)
{
    const std::filesystem::path parent = p.parent_path();
    if (!parent.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        if (ec)
            throw std::runtime_error("cannot create " + parent.string() + ": " + ec.message());
    }

    std::ofstream out(p);
    if (!out)
        throw std::runtime_error("cannot open " + p.string() + " for writing");

    out << doc.dump(4) << "\n";
    if (!out)
        throw std::runtime_error("failed writing " + p.string());
}

void usage(const char* argv0)
{
    std::cerr <<
        "Extracts a device's CLI grammar into the per-mode JSON files flattenDir reads.\n\n"
        "Usage:\n"
        "  " << argv0 << " --mode <file.json> [options]\n\n"
        "Required:\n"
        "  --mode <file>        Mode file to create or update, e.g.\n"
        "                       ../VirtualRouter/commands/GlobalConfiguration.json\n\n"
        "Options:\n"
        "  --prompt <text>      Mode prompt, e.g. \"(config)#\". Kept from the file if absent.\n"
        "  --registry <name>    Registry for the mode. Kept from the file if absent.\n"
        "  --variant <name>     Variant, for modes sharing a prompt.\n"
        "  --at <prefix>        Start below this prefix instead of the mode root.\n"
        "  --host <ip:port>     Device address. Default " << CONNECTION1 << ":" << CONNECTION2 << ".\n"
        "  --depth <n>          Maximum walk depth. Default 12.\n"
        "  --negation           Also probe \"no <cmd> ?\" and mark negate properties.\n"
        "  --variables [n]      Offer repeated subtrees as shared definitions and put\n"
        "                       the ones you name under \"VARIABLES\" in the mode file.\n"
        "                       A subtree is offered once it appears identically at n\n"
        "                       sites. Default 2. Identical means same names, same\n"
        "                       nesting and same descriptions, so two subtrees whose\n"
        "                       help text differs stay separate.\n"
        "  --write              Write the files. Without it, nothing is written and a\n"
        "                       summary of what would change is printed.\n"
        "  --verbose            Trace every help query and recursion decision.\n"
        "  --min-group <n>      Members before a level is tested as a repeatable flag\n"
        "                       group. Default 4. Only used with --recursion.\n"
        "  --recursion          Detect repeatable flag groups. Off by default: without\n"
        "                       it no level is written flat and no \"recursive\" is\n"
        "                       emitted.\n"
        "  --skip <file>        Command prefixes to skip, one per line; blank lines and\n"
        "                       # comments ignored. A prefix matches on whole tokens and\n"
        "                       covers everything under it, so \"show ip\" skips\n"
        "                       \"show ip route\" but not \"show iproute\". A skipped command\n"
        "                       is never queried and never written, so hand-authored keys\n"
        "                       under it are reported as no longer offered.\n\n"
        "With --recursion, a level whose members each re-offer a shrinking subset of\n"
        "that same level is a repeatable flag group: order does not matter, so walking\n"
        "it would explore n! identical commands. Such a level is written flat instead\n"
        "-- \"recursive\" on the parent, and on each member only the recurse_exclude\n"
        "siblings the device actually drops (a member is spent on use, so it never\n"
        "lists itself). Without it the level is walked as an ordinary nested tree.\n\n"
        "This tool writes name, description, subcommands, and the negate properties.\n"
        "config, mode, enum, args, deferred, resolver, action, support, recurse_exclude,\n"
        "recurse_include and the recurse_* properties are hand-authored: they are carried\n"
        "across from the existing file by (path, sibling ordinal) and never generated.\n"
        "A node the device no longer offers is reported, never removed.\n\n"
        "Examples:\n"
        "  " << argv0 << " --mode ../VirtualRouter/commands/GlobalConfiguration.json \\\n"
        "      --prompt \"(config)#\" --registry Global --negation --write\n"
        "  " << argv0 << " --mode ../VirtualRouter/commands/router/Ospf.json \\\n"
        "      --at \"router ospf 1\" --variables\n";
}

} // namespace

int run(int argc, char* argv[])
{
    std::string modePath;
    std::string prompt;
    std::string registry;
    std::string variant;
    std::string startAt;
    bool doVariables = false;
    int variableSites = 2;   // identical sites a subtree needs before it is offered
    std::string host = CONNECTION1;
    int port = CONNECTION2;
    int depth = 12;
    bool doNegation = false;
    bool write = false;
    int minGroup = 4;
    bool detectGroups = false;
    std::string skipPath;

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        auto value = [&](const char* what) -> std::string {
            if (i + 1 >= argc)
            {
                std::cerr << "Error: " << what << " needs a value.\n";
                std::exit(1);
            }
            return argv[++i];
        };

        if (arg == "--mode")           modePath = value("--mode");
        else if (arg == "--prompt")    prompt = value("--prompt");
        else if (arg == "--registry")  registry = value("--registry");
        else if (arg == "--variant")   variant = value("--variant");
        else if (arg == "--at")        startAt = value("--at");
        else if (arg == "--variables")
        {
            doVariables = true;

            // The count is optional, so only consume the next argument when it
            // is one -- a bare --variables must not swallow the flag after it.
            if (i + 1 < argc && isDecimal(argv[i + 1]))
                variableSites = std::stoi(argv[++i]);
        }
        else if (arg == "--depth")     depth = std::stoi(value("--depth"));
        else if (arg == "--negation")  doNegation = true;
        else if (arg == "--write")     write = true;
        else if (arg == "--verbose")   verbose = true;
        else if (arg == "--min-group") minGroup = std::stoi(value("--min-group"));
        else if (arg == "--recursion")    detectGroups = true;
        else if (arg == "--skip")      skipPath = value("--skip");
        else if (arg == "--host")
        {
            const std::string dest = value("--host");
            const size_t colon = dest.find(':');
            host = dest.substr(0, colon);
            if (colon != std::string::npos) port = std::stoi(dest.substr(colon + 1));
        }
        else if (arg == "-h" || arg == "--help") { usage(argv[0]); return 0; }
        else
        {
            std::cerr << "Error: unknown argument '" << arg << "'.\n\n";
            usage(argv[0]);
            return 1;
        }
    }

    if (modePath.empty())
    {
        usage(argv[0]);
        return 1;
    }

    const std::filesystem::path modeFile(modePath);

    json existing = loadJson(modeFile);
    const bool isNew = !existing.contains(KEY_COMMANDS);

    if (prompt.empty() && existing.contains(KEY_PROMPT))
        prompt = existing[KEY_PROMPT].get<std::string>();
    if (registry.empty() && existing.contains(KEY_REGISTRY))
        registry = existing[KEY_REGISTRY].get<std::string>();
    if (variant.empty() && existing.contains(KEY_VARIANT))
        variant = existing[KEY_VARIANT].get<std::string>();

    if (prompt.empty())
    {
        std::cerr << "Error: no --prompt given and '" << modePath
                  << "' has none to keep. A mode file needs one.\n";
        return 1;
    }

    PreservedIndex preserved;
    if (!isNew) preserved.scan(existing[KEY_COMMANDS]);

    // Before the device is touched: a bad path here must not cost a connection
    // and a walk that then runs a command the list was meant to hold back.
    std::vector<std::string> skips;
    if (!skipPath.empty()) skips = loadSkips(skipPath);

    std::cout << "Mode file : " << modePath << (isNew ? "  (new)" : "") << "\n";
    std::cout << "Prompt    : " << prompt
              << (variant.empty() ? "" : "/" + variant) << "\n";
    std::cout << "Registry  : " << (registry.empty() ? "(none)" : registry) << "\n";
    std::cout << "Preserved : " << preserved.size() << " nodes carry hand-authored keys\n";
    if (!skips.empty())
        std::cout << "Skipping  : " << skips.size() << " command prefix"
                  << (skips.size() == 1 ? "" : "es") << " from " << skipPath << "\n";
    std::cout << "Device    : " << host << ":" << port << "\n\n";

    CLIENT_TYPE client;
    client.connect(host, port);

    Session session(client);
    session.prepare();

    std::cout << "Walking" << (startAt.empty() ? "" : " from \"" + startAt + "\"") << " ...\n";

    Walker walker(session, preserved, depth, static_cast<size_t>(minGroup), detectGroups,
                  std::move(skips));
    json commands = walker.walk(startAt, "", 0);
    const bool rootIsRepeatSet = walker.lastWasRepeatSet();

    if (commands.empty())
    {
        std::cerr << "\nThe device returned no commands. Nothing written.\n";
        client.disconnect();
        return 1;
    }

    size_t negated = 0;
    if (doNegation)
    {
        std::cout << "Probing negation ...\n";
        for (json& node : commands)
        {
            extractNegation(node, session, startAt);
            ++negated;
        }
    }

    client.disconnect();


    json variables = json::object();
    size_t namedVariables = 0;
    if (doVariables)
    {
        std::unordered_map<std::string, Candidate> found;
        for (json& node : commands)
        {
            if (!node.contains(KEY_NAME)) continue;
            collectCandidates(node, "/" + node[KEY_NAME].get<std::string>(), found);
        }

        std::vector<Candidate> repeated;
        for (auto& [_, c] : found)
            if (c.sites.size() >= static_cast<size_t>(variableSites))
                repeated.push_back(c);

        std::sort(repeated.begin(), repeated.end(), [](const Candidate& a, const Candidate& b) {
            return a.sites.size() > b.sites.size();
        });

        if (repeated.empty())
        {
            std::cout << "\nNo subtree appears identically at " << variableSites
                      << " or more sites, so none is worth a definition.\n";

            // Near-misses are the common surprise: same members, one site
            // differing somewhere below, so the shapes never match.
            size_t best = 0;
            for (const auto& [_, c] : found) best = std::max(best, c.sites.size());
            if (best > 1)
                std::cout << "  The most repeated one appears at " << best
                          << " sites; --variables " << best << " would offer it.\n";
        }
        else
        {
            if (existing.contains(KEY_VARIABLES) && existing[KEY_VARIABLES].is_object())
                variables = existing[KEY_VARIABLES];

            std::cout << "\n" << repeated.size()
                      << " repeated subtrees. Name the ones worth sharing.\n";

            for (size_t i = 0; i < repeated.size(); ++i)
            {
                const std::string name = promptForName(repeated[i], i + 1, repeated.size());
                if (name.empty())
                {
                    std::cout << "  skipped\n";
                    continue;
                }

                if (variables.contains(name))
                {
                    std::cout << "  '" << name << "' is already defined; "
                                 "not overwriting it.\n";
                    continue;
                }

                variables[name] = repeated[i].sample;

                size_t sites = 0;
                for (json& node : commands)
                    sites += applyVariable(node, repeated[i].shape, name);

                std::cout << "  <" << name << "> defined, " << sites << " sites now refer to it\n";
                ++namedVariables;
            }
        }
    }

    json out = json::object();
    out[KEY_PROMPT] = prompt;
    if (!variant.empty())  out[KEY_VARIANT] = variant;
    if (!registry.empty()) out[KEY_REGISTRY] = registry;
    out[KEY_COMMANDS] = commands;
    if (!variables.empty()) out[KEY_VARIABLES] = variables;
    else if (existing.contains(KEY_VARIABLES)) out[KEY_VARIABLES] = existing[KEY_VARIABLES];

    const std::vector<Anchor> orphans = preserved.unclaimed(walker.claimedAnchors());

    if (rootIsRepeatSet)
        std::cout << "\n  NOTE: the top level of this walk is a repeatable flag group, but\n"
                     "  \"recursive\" belongs on its parent -- which is outside this file.\n"
                     "  Mark the command that leads into it \"recursive\" by hand, or re-run\n"
                     "  --at one word higher so the parent is written here.\n";

    std::cout << "\n--- summary ---\n";
    std::cout << "  help queries        : " << session.queryCount() << "\n";
    std::cout << "  top-level commands  : " << commands.size() << "\n";
    if (doNegation)  std::cout << "  negation probed     : " << negated << " subtrees\n";
    if (doVariables)
        std::cout << "  variables named     : " << namedVariables << "\n";
    std::cout << "  preserved reattached: "
              << walker.claimedAnchors().size() << "/" << preserved.size() << "\n";

    if (!preserved.ambiguous().empty())
    {
        std::cout << "\n  " << preserved.ambiguous().size()
                  << " path(s) are spelled by two different nodes, so neither could be\n"
                     "  reattached automatically -- a node named \"A.B.C.D/nn\" lands on the\n"
                     "  same path as \"A.B.C.D\" nested over \"nn\". Their keys are untouched in\n"
                     "  the old file; move them by hand:\n";
        for (const Anchor& a : preserved.ambiguous())
            std::cout << "      " << a.path << "\n";
    }

    if (!orphans.empty())
    {
        std::cout << "\n  " << orphans.size()
                  << " hand-authored node(s) the device did not offer. Their keys are\n"
                     "  still in the old file; nothing was deleted. Check whether the\n"
                     "  command moved or the device simply lacks it:\n";
        for (size_t i = 0; i < orphans.size() && i < 25; ++i)
            std::cout << "      " << orphans[i].path
                      << (orphans[i].ordinal ? "  [#" + std::to_string(orphans[i].ordinal) + "]" : "")
                      << "\n";
        if (orphans.size() > 25)
            std::cout << "      ... and " << (orphans.size() - 25) << " more\n";
    }

    if (!write)
    {
        std::cout << "\nDry run: nothing written. Re-run with --write to save.\n";
        return 0;
    }

    writeJson(modeFile, out);
    std::cout << "\nWrote " << modeFile.string() << "\n";

    return 0;
}

int main(int argc, char* argv[])
{
    try
    {
        return run(argc, argv);
    }
    catch (const std::exception& e)
    {
        std::cerr << "\nError: " << e.what() << "\n";
        return 1;
    }
}
