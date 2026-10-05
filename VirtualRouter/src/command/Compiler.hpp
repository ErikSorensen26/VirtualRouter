// Compiler.hpp: compiles the grammar and the show formats into one packed binary, and loads it back.

#ifndef COMMAND_COMPILER_HPP
#define COMMAND_COMPILER_HPP

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "FileHeader.hpp"
#include "Image.hpp"

namespace command
{
/// @brief Every string either compiler emits, interned once; ids are dense and first-seen.
class StringPool
{
public:
    /// @brief Id of a string that is absent rather than empty.
    static constexpr uint32_t NONE = 0xFFFFFFFFu;

    /// @brief The id of @p s, interning it if new; NONE for an empty string.
    uint32_t intern(std::string_view s);

    /// @brief The text behind an id; empty for NONE or an id never issued.
    std::string_view text(uint32_t id) const;

    /// @brief Number of strings interned so far.
    size_t size() const { return strings.size(); }

    /// @brief Lays the blob out, one StrRef per id; a string that ends a longer one points into it.
    void pack(std::vector<StrRef>& refs, std::vector<char>& blob) const;

private:
    struct Hash
    {
        using is_transparent = void;
        size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };

    std::deque<std::string> strings; ///< Deque so a view into an entry survives growth.
    std::unordered_map<std::string_view, uint32_t, Hash, std::equal_to<>> ids;
};

/// @brief What both compilers share while compiling: the string pool and a place to warn.
struct CompileContext
{
    StringPool strings;

    /// @brief Reports a problem that does not stop compilation, on stderr.
    void warn(std::string_view msg) const;
};

/// @brief Where the two compilers read from; an empty or missing showDir compiles no formats.
struct Sources
{
    std::string grammarDir;
    std::string showDir;
};

constexpr std::string_view GRAMMAR_EXT = ".json";
constexpr std::string_view SHOW_EXT = ".xml";

/// @brief Every file under @p dir with extension @p ext, recursively, sorted so the binary is reproducible.
std::vector<std::string> sourceFiles(const std::string& dir, std::string_view ext);

/// @brief Hash of each matching file's relative path and bytes, for staleness checks; 0 when unreadable.
uint32_t hashDir(const std::string& dir, std::string_view ext);

/// @brief Runs both compilers and packs their output behind one header.
std::vector<std::byte> compile(const Sources& sources);

/// @brief Compiles @p sources and writes the binary to @p binaryPath atomically.
void build(const Sources& sources, const std::string& binaryPath);

/// @brief Maps @p binaryPath, recompiling first when it is missing, stale or from another build.
Image load(const Sources& sources, const std::string& binaryPath);
}

#endif // COMMAND_COMPILER_HPP
