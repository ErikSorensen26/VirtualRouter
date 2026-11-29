/**
 * @file TextCursor.hpp
 * @brief The pieces shared by the hand-written text parsers behind Json.hpp and Xml.hpp.
 * @ingroup UTILS
 */

#ifndef TEXT_CURSOR_HPP
#define TEXT_CURSOR_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <stdexcept>
#include <fstream>

namespace utils
{
/**
 * @brief A read position over borrowed text, with the primitives a recursive-descent parser needs.
 * @ingroup UTILS
 *
 * Only what Json.hpp's and Xml.hpp's parsers do identically lives here: a read cursor over borrowed text, UTF-8
 * encoding of a decoded code point, and whole-file reading. Their grammars, node types, escaping and writers stay in
 * their own files.
 *
 * Meant as a private base, so a parser calls @ref peek and @ref get unqualified
 * while the cursor stays an implementation detail of it.
 *
 * End of input reads as '\\0' through @ref peek, which matches no production, so
 * dispatch on the next character needs no separate bounds test. @ref get treats
 * it as an error instead, for positions where another character must exist.
 */
class TextCursor
{
protected:
    /**
     * @brief Starts reading at the beginning of @p text.
     *
     * @param text   Borrowed for the lifetime of the parse; must outlive the parser.
     * @param name   Format name for error messages, e.g. "json".
     */
    TextCursor(std::string_view text, const char* name) : s(text), format(name) {}

    std::string_view s; ///< Borrowed document text.
    size_t pos = 0;     ///< Read cursor, as a byte offset into @ref s.

    /**
     * @brief Aborts the parse with @p msg and the current offset.
     *
     * The single exit for every parse failure; `[[noreturn]]` so callers can use
     * it in place of a value.
     *
     * @param msg What went wrong.
     *
     * @throws std::runtime_error always, as "<format> parse error at byte N: <msg>".
     */
    [[noreturn]] void fail(const std::string& msg) const
    {
        throw std::runtime_error(std::string(format) + " parse error at byte " + std::to_string(pos) + ": " + msg);
    }

    /// @brief The next character without consuming it; end of input reads as '\\0'.
    char peek() const
    {
        return pos < s.size() ? s[pos] : '\0';
    }

    /// @brief Consumes and returns the next character. @throws std::runtime_error at end of input.
    char get()
    {
        if (pos >= s.size()) fail("unexpected end of input");
        return s[pos++];
    }

    /// @brief Consumes the next character, which must be @p c. @throws std::runtime_error otherwise.
    void expect(char c)
    {
        if (get() != c) fail(std::string("expected '") + c + "'");
    }

    /// @brief True when @p lit sits at the cursor; does not advance. Safe at the end of the text.
    bool startsWith(std::string_view lit) const
    {
        return s.substr(pos, lit.size()) == lit;
    }

    /// @brief Consumes @p lit if it sits at the cursor. @return True if it matched.
    bool consumeLiteral(std::string_view lit)
    {
        if (!startsWith(lit)) return false;
        pos += lit.size();
        return true;
    }

    /// @brief Space, tab, line feed or carriage return; the set JSON and XML agree on.
    static bool isSpace(char c)
    {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    }

    /// @brief Advances past any run of whitespace. @return True if any was skipped.
    bool skipWhitespace()
    {
        const size_t start = pos;
        while (pos < s.size() && isSpace(s[pos])) ++pos;
        return pos != start;
    }

private:
    const char* format; ///< Format name, for error messages.
};

/**
 * @brief Appends one code point to @p out as UTF-8.
 *
 * The four branches are the four UTF-8 lengths, chosen by how many bits @p cp
 * needs. @p cp is not validated: a lone surrogate encodes as three bytes in the
 * CESU-8 style rather than being rejected, so callers that care check first.
 *
 * @param out String appended to.
 * @param cp Code point.
 */
inline void appendUtf8(std::string& out, uint32_t cp)
{
    if (cp <= 0x7F)
    {
        out.push_back(static_cast<char>(cp));
    }
    else if (cp <= 0x7FF)
    {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else if (cp <= 0xFFFF)
    {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else
    {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

/**
 * @brief Reads a whole file into one buffer.
 *
 * Read whole rather than streamed so a parser can work on one contiguous view
 * and report a single byte offset for any error. Opened in binary mode so no
 * byte is rewritten on the way in.
 *
 * @param path Filesystem path to read.
 * @param who  Caller name for error messages, e.g. "utils::json::load".
 * @return The file's bytes.
 *
 * @throws std::runtime_error if the file cannot be opened or ends early.
 */
inline std::string readFile(const std::string& path, const char* who)
{
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) throw std::runtime_error(std::string(who) + ": cannot open " + path);
    auto size = static_cast<size_t>(f.tellg());
    f.seekg(0);
    std::string buf(size, '\0');
    if (size && !f.read(buf.data(), static_cast<std::streamsize>(size)))
        throw std::runtime_error(std::string(who) + ": short read on " + path);
    return buf;
}
} // namespace utils

#endif // TEXT_CURSOR_HPP
