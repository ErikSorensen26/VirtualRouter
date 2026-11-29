// Compiler.cpp

#include "Compiler.h"
#include "tree/TreeCompiler.h"
#include "show/ShowCompiler.h"
#include "registry/config/ConfigFieldHash.h"
#include "registry/action/ActionFieldResolver.hpp"
#include "cli/session/Token.hpp"
#include "security/crypto/digest/Xxh3.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace command
{
uint32_t StringPool::intern(std::string_view s)
{
    if (s.empty()) return NONE;

    auto it = ids.find(s);
    if (it != ids.end()) return it->second;

    if (strings.size() >= NONE)
        throw std::runtime_error("command::StringPool: string count exceeds uint32");

    const uint32_t id = static_cast<uint32_t>(strings.size());
    const std::string& kept = strings.emplace_back(s);
    ids.emplace(std::string_view(kept), id);
    return id;
}

std::string_view StringPool::text(uint32_t id) const
{
    if (id >= strings.size()) return {};
    return strings[id];
}

void StringPool::pack(std::vector<StrRef>& refs, std::vector<char>& blob) const
{
    refs.assign(strings.size(), StrRef{});
    blob.clear();

    // Descending by reversed text puts every tail right after a string it ends, so one comparison finds each share.
    std::vector<uint32_t> order(strings.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [this](uint32_t a, uint32_t b)
    {
        const std::string& sa = strings[a];
        const std::string& sb = strings[b];
        return std::lexicographical_compare(sb.rbegin(), sb.rend(), sa.rbegin(), sa.rend());
    });

    const std::string* host = nullptr;
    StrRef hostRef{};

    for (uint32_t id : order)
    {
        const std::string& s = strings[id];

        const bool isTail = host && s.size() <= host->size()
            && std::equal(s.rbegin(), s.rend(), host->rbegin());

        if (isTail)
        {
            refs[id] = { hostRef.off + hostRef.len - static_cast<uint32_t>(s.size()),
                         static_cast<uint32_t>(s.size()) };
            continue;
        }

        if (blob.size() + s.size() > UINT32_MAX)
            throw std::runtime_error("command::StringPool: blob exceeds uint32");

        refs[id] = { static_cast<uint32_t>(blob.size()), static_cast<uint32_t>(s.size()) };
        blob.insert(blob.end(), s.begin(), s.end());
        host = &s;
        hostRef = refs[id];
    }
}

void CompileContext::warn(std::string_view msg) const
{
    std::fprintf(stderr, "%.*s\n", static_cast<int>(msg.size()), msg.data());
}

std::vector<std::string> sourceFiles(const std::string& dir, std::string_view ext)
{
    namespace fs = std::filesystem;

    std::vector<std::string> paths;
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return paths;

    for (const fs::directory_entry& e : fs::recursive_directory_iterator(dir))
        if (e.is_regular_file() && e.path().extension() == ext)
            paths.push_back(e.path().string());

    std::sort(paths.begin(), paths.end());
    return paths;
}

uint32_t hashDir(const std::string& dir, std::string_view ext)
{
    namespace fs = std::filesystem;

    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return 0;

    // XXH3-64
    security::digest::Xxh3_64 h;
    h.init();
    auto mix = [&h](std::string_view bytes)
    {
        h.update(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    };

    for (const std::string& p : sourceFiles(dir, ext))
    {
        std::ifstream in(p, std::ios::binary);
        if (!in) return 0;

        std::ostringstream body;
        body << in.rdbuf();
        if (!in && !in.eof()) return 0;

        mix(fs::relative(p, dir, ec).generic_string());
        mix(body.str());
    }

    uint8_t digest[security::digest::Xxh3_64::DIGEST];
    h.final(digest);
    uint64_t full = 0;
    for (size_t i = 0; i < sizeof(digest); ++i)
        full |= uint64_t(digest[i]) << (8 * i);

    const uint32_t h32 = static_cast<uint32_t>(full) ^ static_cast<uint32_t>(full >> 32);

    // Reserved for "could not read", so a real hash never collides with it.
    return h32 ? h32 : 1u;
}

namespace
{
// One cmd path's words, and which of them begin an element's cmd.
struct CmdWords
{
    std::vector<std::string_view> words;
    std::vector<bool> starts;
};

CmdWords splitCmdPath(std::string_view path)
{
    CmdWords out;
    bool start = true;
    size_t from = 0;
    while (from <= path.size())
    {
        size_t to = path.find_first_of(" /", from);
        if (to == std::string_view::npos) to = path.size();
        if (to > from)
        {
            out.words.push_back(path.substr(from, to - from));
            out.starts.push_back(start);
            start = false;
        }
        if (to < path.size() && path[to] == '/') start = true;
        from = to + 1;
    }
    return out;
}

// Walks the grammar the way the interpreter consumes words: one cmd's words back to back, anything typed between two cmds.
struct CmdPathWalker
{
    const StringPool& strings;
    const std::vector<cli::tree::CommandNode>& nodes;
    const CmdWords& path;
    std::set<std::pair<uint32_t, size_t>> seen;

    bool reach(uint32_t at, size_t k)
    {
        if (k == path.words.size()) return true;
        if (!seen.emplace(at, k).second) return false;

        const cli::tree::CommandNode& n = nodes[at];
        for (uint32_t i = 0; i < n.subcmdSiz; ++i)
        {
            const uint32_t c = n.subcmdOff + i;
            const uint16_t nameId = nodes[c].nameId;
            const std::string_view name = nameId == cli::tree::CommandNode::STR_NONE ? std::string_view{} : strings.text(nameId);

            // A recursive set re-offers its siblings, so the next word may also be one of them.
            if (name == path.words[k]
                && (reach(c, k + 1) || (n.has(cli::tree::CommandNode::RECURSIVE) && reach(at, k + 1))))
                return true;

            // Values never reach the interpreter's words; another keyword only between two cmds.
            const bool value = cli::matchVolatilePattern(name) != cli::P_NONE;
            if ((value || path.starts[k]) && reach(c, k)) return true;
        }
        return false;
    }
};

// Every cmd path in a format must be typeable after an action that renders it; a format no action renders is left alone.
void checkCmdPaths(const StringPool& strings, const cli::tree::compiler::Output& tree,
                   const show::compiler::Output& shows)
{
    std::unordered_map<std::string_view, std::vector<uint32_t>> renderers;
    for (uint32_t i = 0; i < tree.nodes.size(); ++i)
    {
        const cli::tree::CommandNode& n = tree.nodes[i];
        if (!n.hasAction()) continue;

        const std::string_view format = action::actionShowFormatIn(action::RegistryEntries{},
            n.fieldRegistryId(), static_cast<uint16_t>(n.enumIndex()));
        if (!format.empty()) renderers[format].push_back(i);
    }

    for (const auto& [format, nodes] : renderers)
    {
        const bool compiled = std::any_of(shows.cmdPaths.begin(), shows.cmdPaths.end(),
            [&](const show::compiler::CmdPaths& f) { return f.format == format; });
        if (!compiled)
            throw std::runtime_error("command::compile: show format '" + std::string(format)
                + "' is named by a SHOW_ACTION but no show file declares <show name=\"" + std::string(format) + "\">");
    }

    for (const show::compiler::CmdPaths& f : shows.cmdPaths)
    {
        auto it = renderers.find(f.format);
        if (it == renderers.end()) continue;

        for (const std::string& p : f.paths)
        {
            const CmdWords path = splitCmdPath(p);
            CmdPathWalker walker{ strings, tree.nodes, path, {} };
            if (std::none_of(it->second.begin(), it->second.end(), [&](uint32_t a) { return walker.reach(a, 0); }))
                throw std::runtime_error("command::compile: show format '" + f.format + "': cmd '" + p
                    + "' is not on any line of an action that renders it");
        }
    }

    for (uint32_t i = 0; i < tree.nodes.size(); ++i)
    {
        const cli::tree::CommandNode& n = tree.nodes[i];
        if (!n.hasShow()) continue;

        const bool compiled = std::any_of(shows.formats.begin(), shows.formats.end(),
            [&](const show::Format& f) { return f.nameHash == n.showFormatHash(); });
        if (!compiled)
            throw std::runtime_error("command::compile: a \"show\" node names a format"
                " that no show file declares <show name=\"...\"> for");
    }
}

// Lays every section out behind one header, in the order FileHeader.hpp documents.
std::vector<std::byte> link(const StringPool& strings, const cli::tree::compiler::Output& tree,
                            const show::compiler::Output& shows)
{
    std::vector<StrRef> refs;
    std::vector<char> blob;
    strings.pack(refs, blob);

    auto count = [](size_t n, const char* what)
    {
        if (n > UINT32_MAX)
            throw std::runtime_error(std::string("command::link: ") + what + " count exceeds uint32");
        return static_cast<uint32_t>(n);
    };

    FileHeader header{};
    header.modeCount    = count(tree.modes.size(), "mode");
    header.nodeCount    = count(tree.nodes.size(), "node");
    header.formatCount  = count(shows.formats.size(), "format");
    header.elementCount = count(shows.elements.size(), "element");
    header.attrCount    = count(shows.attributes.size(), "attribute");
    header.strCount     = count(refs.size(), "string");
    header.blobSize     = count(blob.size(), "blob byte");
    header.registryHash = config::REGISTRY_FIELD_HASH_VALUE;
    header.grammarHash  = tree.sourceHash;
    header.showHash     = shows.sourceHash;

    std::vector<std::byte> out;
    out.reserve(sizeof(FileHeader)
              + tree.modes.size() * sizeof(cli::tree::ModeEntryNode)
              + tree.nodes.size() * sizeof(cli::tree::CommandNode)
              + shows.formats.size() * sizeof(show::Format)
              + shows.elements.size() * sizeof(show::Element)
              + shows.attributes.size() * sizeof(show::Attribute)
              + refs.size() * sizeof(StrRef)
              + blob.size());

    auto write = [&](const auto& records)
    {
        const auto* bytes = reinterpret_cast<const std::byte*>(records.data());
        out.insert(out.end(), bytes, bytes + records.size() * sizeof(*records.data()));
    };
    const auto* headerBytes = reinterpret_cast<const std::byte*>(&header);
    out.insert(out.end(), headerBytes, headerBytes + sizeof(FileHeader));
    write(tree.modes);
    write(tree.nodes);
    write(shows.formats);
    write(shows.elements);
    write(shows.attributes);
    write(refs);
    write(blob);
    return out;
}
}

std::vector<std::byte> compile(const Sources& sources)
{
    CompileContext ctx;
    const cli::tree::compiler::Output tree = cli::tree::compiler::compile(ctx, sources.grammarDir);
    const show::compiler::Output shows = show::compiler::compile(ctx, sources.showDir);
    if (!sources.showDir.empty())
        checkCmdPaths(ctx.strings, tree, shows);
    return link(ctx.strings, tree, shows);
}

void build(const Sources& sources, const std::string& binaryPath)
{
    std::vector<std::byte> bytes = compile(sources);

    const std::string tmpPath = binaryPath + ".tmp";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out)
            throw std::runtime_error("command::build: cannot open " + tmpPath);
        out.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
        if (!out)
            throw std::runtime_error("command::build: short write on " + tmpPath);
    }

    if (std::rename(tmpPath.c_str(), binaryPath.c_str()) != 0)
    {
        std::remove(tmpPath.c_str());
        throw std::runtime_error("command::build: cannot rename onto " + binaryPath);
    }
}

Image load(const Sources& sources, const std::string& binaryPath)
{
    const uint32_t grammar = hashDir(sources.grammarDir, GRAMMAR_EXT);
    const uint32_t shows = hashDir(sources.showDir, SHOW_EXT);

    try
    {
        Image image(Storage::mapFile(binaryPath));

        // Unreadable grammar sources leave nothing to rebuild from, so the existing binary is trusted.
        const FileHeader& h = *image.fileHeader();
        if (grammar == 0 || (h.grammarHash == grammar && h.showHash == shows))
            return image;
    }
    catch (const std::runtime_error&)
    {
        // Missing, truncated or from another build: rebuilt below.
    }

    build(sources, binaryPath);
    return Image(Storage::mapFile(binaryPath));
}
}
