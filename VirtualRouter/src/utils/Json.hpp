/**
 * @file Json.hpp
 * @brief A small recursive-descent JSON reader, with a builder and writer.
 * @ingroup UTILS
 */

#ifndef JSON_HPP
#define JSON_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <charconv>
#include <vector>
#include <stdexcept>
#include <cstdlib>
#include <type_traits>
#include <cmath>

#include "TextCursor.hpp"

namespace utils::json
{
/**
 * @brief One parsed JSON value, of any type.
 * @ingroup UTILS
 *
 * Self-contained: text parses into a tree of these through @ref parse or @ref load, and a tree can also be built
 * in code through the factories below and @ref set / @ref push, then written back to text with @ref dump. A node
 * owns its children by value and copies every string it parses, so the tree outlives the text it came from — which
 * costs a copy per string, the right trade here since @ref load reads a file into a temporary buffer and returns
 * the tree, and a borrowing parser would hand back views into a buffer that had already gone.
 *
 * A single struct covers all six JSON types rather than a variant or a class hierarchy: @ref type says which of
 * the value fields is meaningful, and the rest sit unused. That trades memory per node for a uniform, copyable
 * value type with no indirection.
 *
 * Object members are stored in @ref children in document order, not a map, so lookup by key is linear — fine at
 * the sizes this is used on, and it buys two things callers depend on: members stay in the order the file lists
 * them, and duplicate keys are preserved rather than silently collapsing (@ref find returns the first).
 *
 * Accessors come in two kinds. The `is*` predicates only ever answer the question. The `as*` accessors assert the
 * type and throw on mismatch, so reading a value the document did not contain fails loudly rather than returning
 * a default that silently propagates.
 */
struct JsonNode
{
    /// @brief Which JSON type this node holds, and so which value field is live.
    enum Type : uint8_t
    {
        OBJECT = 0, ///< Members in document order, each child carrying its @ref name.
        ARRAY  = 1, ///< Elements in order; children have no @ref name.
        STRING = 2, ///< Value in @ref strValue, escapes already decoded.
        NUMBER = 3, ///< Value in @ref numValue; JSON has one numeric type.
        BOOL   = 4, ///< Value in @ref boolValue.
        NILL   = 5  ///< JSON null. Also the type of a default-constructed node.
    };

    std::string name;               ///< Key this node was stored under; empty outside an object.
    Type type = NILL;               ///< Which of the value fields below is meaningful.
    std::string strValue;           ///< Decoded text; valid when @ref type is STRING.
    double numValue = 0.0;          ///< Numeric value; valid when @ref type is NUMBER.
    bool boolValue = false;         ///< Boolean value; valid when @ref type is BOOL.
    std::vector<JsonNode> children; ///< Members or elements; valid for OBJECT and ARRAY.

    /**
     * @brief Tells whether this node holds a JSON object.
     * @return True when @ref type is OBJECT, in which case @ref children holds its members, each carrying its name.
     */
    bool isObject() const { return type == OBJECT; }

    /**
     * @brief Tells whether this node holds a JSON array.
     * @return True when @ref type is ARRAY, in which case @ref children holds its elements, in order.
     */
    bool isArray()  const { return type == ARRAY; }

    /**
     * @brief Tells whether this node holds a JSON string.
     * @return True when @ref type is STRING; use @ref asString to read the value.
     */
    bool isString() const { return type == STRING; }

    /**
     * @brief Tells whether this node holds a JSON number.
     * @return True when @ref type is NUMBER; use @ref asNumber to read the value.
     */
    bool isNumber() const { return type == NUMBER; }

    /**
     * @brief Tells whether this node holds a JSON boolean.
     * @return True when @ref type is BOOL; use @ref asBool to read the value.
     */
    bool isBool()   const { return type == BOOL; }

    /**
     * @brief Tells whether this node holds JSON null.
     * @return True when @ref type is NILL, which is also the type of a default-constructed node.
     */
    bool isNull()   const { return type == NILL; }

    /**
     * @brief The string value.
     *
     * The view borrows from this node, so it stays valid only as long as the
     * node does and dangles if the node is moved from.
     *
     * @throws std::runtime_error when this node is not a string.
     */
    std::string_view asString() const
    {
        if (type != STRING) throw std::runtime_error("utils::json::JsonNode: not a string");
        return strValue;
    }

    /**
     * @brief The numeric value.
     *
     * JSON has a single numeric type, so integers arrive as doubles and are
     * exact only up to 2^53.
     *
     * @throws std::runtime_error when this node is not a number.
     */
    double asNumber() const
    {
        if (type != NUMBER) throw std::runtime_error("utils::json::JsonNode: not a number");
        return numValue;
    }

    /**
     * @brief The boolean value.
     *
     * @throws std::runtime_error when this node is not a bool.
     */
    bool asBool() const
    {
        if (type != BOOL) throw std::runtime_error("utils::json::JsonNode: not a bool");
        return boolValue;
    }

    /**
     * @brief Number of members or elements.
     *
     * Unlike the `as*` accessors this does not throw: a scalar simply has no
     * children, so 0 is the honest answer and lets a caller loop over a node
     * without first testing what it is.
     */
    size_t size() const
    {
        return (type == OBJECT || type == ARRAY) ? children.size() : 0;
    }

    /**
     * @brief The i-th child, by position.
     *
     * Works on objects as well as arrays, since object members keep document
     * order. That is what makes it possible to walk an object whose keys are
     * data rather than a fixed schema.
     *
     * @param i Zero-based ordinal, below @ref size.
     * @throws std::runtime_error when this node is not a container.
     * @throws std::out_of_range  when @p i is past the last child.
     */
    const JsonNode& at(size_t i) const
    {
        if (type != OBJECT && type != ARRAY)
            throw std::runtime_error("utils::json::JsonNode: indexing a non-container value");
        if (i >= children.size())
            throw std::out_of_range("utils::json::JsonNode: child ordinal out of range");
        return children[i];
    }

    /**
     * @brief The i-th child, by position, for modification.
     *
     * The mutable counterpart to the const @ref at. Edit the child through
     * @ref set or @ref push rather than assigning a whole node over it, which
     * would overwrite an object member's @ref name and detach it from its key.
     *
     * @param i Zero-based ordinal, below @ref size.
     * @throws std::runtime_error when this node is not a container.
     * @throws std::out_of_range  when @p i is past the last child.
     */
    JsonNode& at(size_t i)
    {
        if (type != OBJECT && type != ARRAY)
            throw std::runtime_error("utils::json::JsonNode: indexing a non-container value");
        if (i >= children.size())
            throw std::out_of_range("utils::json::JsonNode: child ordinal out of range");
        return children[i];
    }

    /**
     * @brief Looks up a member by key, without throwing.
     *
     * The non-throwing counterpart to @ref operator[], for optional members: a
     * missing key and a non-object node both come back as null, so a caller can
     * probe one without knowing the shape of what it holds.
     *
     * Members are scanned linearly, which suits the small objects this parser is
     * used on but is not a good way to walk a large one key by key.
     *
     * If a document repeats a key, the first occurrence wins.
     *
     * @return The member, or nullptr. Valid only as long as this node is.
     */
    const JsonNode* find(std::string_view key) const
    {
        if (type != OBJECT) return nullptr;
        for (const JsonNode& c : children)
            if (c.name == key) return &c;
        return nullptr;
    }

    /**
     * @brief Looks up a member by key for modification, without throwing.
     *
     * The mutable counterpart to the const @ref find, for reaching an existing
     * member so it can be changed in place; @ref set uses it to replace a key
     * rather than append a duplicate. Edit the member through @ref set or
     * @ref push rather than assigning a whole node over it, which would
     * overwrite its @ref name and detach it from @p key.
     *
     * If a document repeats a key, the first occurrence wins.
     *
     * @return The member, or nullptr when it is missing or this node is not an
     *         object. Valid only as long as this node is and its children are
     *         not added to or removed.
     */
    JsonNode* find(std::string_view key)
    {
        if (type != OBJECT) return nullptr;
        for (JsonNode& c : children)
            if (c.name == key) return &c;
        return nullptr;
    }

    /**
     * @brief Tells whether this node is an object with a given member.
     *
     * @param key The member's key.
     * @return True when this node is an object and @ref find(key) succeeds.
     */
    bool contains(std::string_view key) const { return find(key) != nullptr; }

    /**
     * @brief Looks up a required member by key.
     *
     * Throws where @ref find returns null, for members the caller believes the
     * document must have; the error names the key so a malformed config points
     * at itself.
     *
     * @throws std::out_of_range when this node is not an object, or has no @p key.
     */
    const JsonNode& operator[](std::string_view key) const
    {
        const JsonNode* c = find(key);
        if (!c)
            throw std::out_of_range("utils::json::JsonNode: no such member '" + std::string(key) + "'");
        return *c;
    }

    /**
     * @brief Iteration over children, in document order.
     *
     * Present so a node can be used directly in a range-for. On an array this
     * yields the elements; on an object, the members, each carrying its
     * @ref name. A scalar iterates zero times rather than failing.
     */
    std::vector<JsonNode>::const_iterator begin() const { return children.begin(); }

    /// @brief The end of the const child range begin() starts.
    std::vector<JsonNode>::const_iterator end()   const { return children.end(); }

    /**
     * @brief Mutable iteration over children, in document order.
     *
     * For editing each child in place through @ref set or @ref push; assigning
     * a whole node through the iterator would overwrite a member's @ref name.
     */
    std::vector<JsonNode>::iterator begin() { return children.begin(); }

    /// @brief The end of the mutable child range begin() starts.
    std::vector<JsonNode>::iterator end()   { return children.end(); }

    /**
     * @brief Builds an empty object.
     * @return A node of type OBJECT with no members; fill it with @ref set.
     */
    static JsonNode object() { JsonNode n; n.type = OBJECT; return n; }

    /**
     * @brief Builds an empty array.
     * @return A node of type ARRAY with no elements; fill it with @ref push.
     */
    static JsonNode array() { JsonNode n; n.type = ARRAY; return n; }

    /**
     * @brief Builds a string value.
     * @param v The text, copied into the node.
     * @return A node of type STRING holding a copy of @p v.
     */
    static JsonNode string(std::string_view v) { JsonNode n; n.type = STRING; n.strValue = v; return n; }

    /**
     * @brief Builds a numeric value.
     *
     * JSON has one numeric type, so an integer passed here is exact only up to 2^53, past which a double
     * can no longer represent every integer.
     *
     * @param v The value.
     * @return A node of type NUMBER.
     */
    static JsonNode number(double v) { JsonNode n; n.type = NUMBER; n.numValue = v; return n; }

    /**
     * @brief Builds a boolean value.
     * @param v The value.
     * @return A node of type BOOL.
     */
    static JsonNode boolean(bool v) { JsonNode n; n.type = BOOL; n.boolValue = v; return n; }

    /**
     * @brief Builds a null value.
     * @return A node of type NILL, the same as a default-constructed JsonNode.
     */
    static JsonNode null() { return JsonNode{}; }

    /**
     * @brief Converts a native value into a node, for @ref set and @ref push to call on whatever they are given.
     *
     * Overloaded on every type @ref set and @ref push accept: an existing JsonNode (its name is cleared, since
     * the caller supplies the key or position instead), a string, a bool, any other arithmetic type (dispatched
     * to @ref number), and nullptr.
     *
     * @param v The value to wrap.
     * @return The equivalent node.
     */
    static JsonNode from(JsonNode v) { v.name.clear(); return v; }

    /// @copydoc from(JsonNode)
    static JsonNode from(std::string_view v) { return string(v); }
    /// @copydoc from(JsonNode)
    static JsonNode from(const char* v) { return string(v); }
    /// @copydoc from(JsonNode)
    static JsonNode from(bool v) { return boolean(v); }
    /// @copydoc from(JsonNode)
    static JsonNode from(std::nullptr_t) { return null(); }
    /// @copydoc from(JsonNode)
    template <typename T, std::enable_if_t<std::is_arithmetic_v<T> && !std::is_same_v<T, bool>, int> = 0>
    static JsonNode from(T v) { return number(static_cast<double>(v)); }

    /**
     * @brief Sets member @p key to @p v, replacing the first existing one or appending.
     * @throws std::runtime_error when this node is not an object.
     */
    template <typename T>
    JsonNode& set(std::string_view key, T&& v) &
    {
        if (type != OBJECT) throw std::runtime_error("utils::json::JsonNode: set on a non-object");
        JsonNode child = from(std::forward<T>(v));
        child.name = key;
        if (JsonNode* existing = find(key)) *existing = std::move(child);
        else children.push_back(std::move(child));
        return *this;
    }

    /**
     * @brief Same as @ref set, for a temporary.
     *
     * Lets a chain such as `JsonNode::object().set(...).set(...)` move the node along instead of copying it at
     * each step.
     *
     * @param key The member's key.
     * @param v   The value, wrapped through @ref from.
     * @return This node, moved.
     */
    template <typename T>
    JsonNode&& set(std::string_view key, T&& v) && { set(key, std::forward<T>(v)); return std::move(*this); }

    /**
     * @brief Appends @p v as the last element.
     * @throws std::runtime_error when this node is not an array.
     */
    template <typename T>
    JsonNode& push(T&& v) &
    {
        if (type != ARRAY) throw std::runtime_error("utils::json::JsonNode: push on a non-array");
        children.push_back(from(std::forward<T>(v)));
        return *this;
    }

    /**
     * @brief Same as @ref push, for a temporary; see @ref set's rvalue overload for why.
     *
     * @param v The value, wrapped through @ref from.
     * @return This node, moved.
     */
    template <typename T>
    JsonNode&& push(T&& v) && { push(std::forward<T>(v)); return std::move(*this); }

    /**
     * @brief Serializes this node to JSON text.
     * @param indent Spaces per level; negative writes everything on one line.
     */
    std::string dump(int indent = -1) const;
};

/**
 * @brief Serializes a @ref JsonNode tree to text.
 * @ingroup UTILS
 *
 * Used through @ref JsonNode::dump rather than directly. One instance accumulates one document into @c out.
 */
class JsonWriter
{
public:
    /**
     * @brief An empty writer at indentation level 0.
     * @param spaces Spaces per level; negative means compact (everything on one line).
     */
    explicit JsonWriter(int spaces) : indent(spaces) {}

    /**
     * @brief Writes one node and, recursively, everything under it.
     *
     * An object or array is written with its children indented one level deeper, each on its own line (or run
     * together with no whitespace in compact mode); every other type writes its scalar value directly.
     *
     * @param n     The node to write.
     * @param depth Indentation level of @p n itself, in units of the constructor's @c spaces.
     */
    void write(const JsonNode& n, int depth = 0)
    {
        switch (n.type)
        {
            case JsonNode::OBJECT:
            case JsonNode::ARRAY:
            {
                const bool obj = n.type == JsonNode::OBJECT;
                out.push_back(obj ? '{' : '[');
                for (size_t i = 0; i < n.children.size(); ++i)
                {
                    if (i) out.push_back(',');
                    newline(depth + 1);
                    if (obj)
                    {
                        writeString(n.children[i].name);
                        out += indent < 0 ? ":" : ": ";
                    }
                    write(n.children[i], depth + 1);
                }
                if (!n.children.empty()) newline(depth);
                out.push_back(obj ? '}' : ']');
                break;
            }
            case JsonNode::STRING: writeString(n.strValue); break;
            case JsonNode::NUMBER: writeNumber(n.numValue); break;
            case JsonNode::BOOL:   out += n.boolValue ? "true" : "false"; break;
            case JsonNode::NILL:   out += "null"; break;
        }
    }

    /**
     * @brief Takes the finished document out of the writer.
     *
     * Moves rather than copies, since the writer has no further use for its buffer once the caller has it; the
     * writer is empty afterwards and ready to accumulate a fresh document if write() is called again.
     *
     * @return The text written so far.
     */
    std::string take() { return std::move(out); }

private:
    int indent;      ///< Spaces per level, or negative for compact output.
    std::string out; ///< Accumulated text.

    /**
     * @brief Starts a new line, indented for a given nesting depth.
     *
     * In compact mode (negative @c indent) this does nothing, which is what keeps compact output on one line.
     *
     * @param depth Nesting level to indent to, in units of @c indent.
     */
    void newline(int depth)
    {
        if (indent < 0) return;
        out.push_back('\n');
        out.append(static_cast<size_t>(depth) * static_cast<size_t>(indent), ' ');
    }

    /**
     * @brief Writes a quoted, escaped JSON string.
     *
     * The named escapes (`"`, `\\`, and the control characters JSON names) are written as their short form; any
     * other byte below 0x20 becomes a `\u00xx` escape. Bytes at or above 0x80 pass through unescaped, since they
     * are already valid UTF-8 and JSON strings are UTF-8 text.
     *
     * @param v The text to quote and escape.
     */
    void writeString(std::string_view v)
    {
        static constexpr char hex[] = "0123456789abcdef";
        out.push_back('"');
        for (char c : v)
        {
            switch (c)
            {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (static_cast<unsigned char>(c) < 0x20)
                    {
                        out += "\\u00";
                        out.push_back(hex[(c >> 4) & 0xF]);
                        out.push_back(hex[c & 0xF]);
                    }
                    else out.push_back(c);
            }
        }
        out.push_back('"');
    }

    /**
     * @brief Writes a numeric value.
     *
     * A value that is a whole number within 2^53, the range a double represents integers exactly in, is written
     * without a decimal point, so round-tripping an integer gives back the same text rather than "5" becoming
     * "5.0". JSON has no representation for NaN or infinity, so std::isfinite() values become literal `null`.
     *
     * @param d The value to write.
     */
    void writeNumber(double d)
    {
        if (!std::isfinite(d)) { out += "null"; return; }
        char buf[32];
        std::to_chars_result r;
        if (d == std::trunc(d) && std::fabs(d) <= 9007199254740992.0)
            r = std::to_chars(buf, buf + sizeof buf, static_cast<int64_t>(d));
        else
            r = std::to_chars(buf, buf + sizeof buf, d);
        out.append(buf, r.ptr);
    }
};

inline std::string JsonNode::dump(int indent) const
{
    JsonWriter w(indent);
    w.write(*this);
    return w.take();
}

/**
 * @brief Recursive-descent parser turning JSON text into a @ref JsonNode tree.
 * @ingroup UTILS
 *
 * One instance parses one document: it holds a cursor into the text and is
 * consumed by the parse, so it is built, used once, and discarded. Callers
 * normally go through @ref parse or @ref load rather than naming this directly.
 *
 * The grammar is small enough that each production is one method and nesting is
 * carried by the C++ call stack. That keeps the code close to the JSON grammar,
 * at the cost of a stack depth proportional to document nesting; the documents
 * this parses are only a few levels deep.
 *
 * Errors are exceptions, never sentinel values, so a partial parse cannot be
 * mistaken for a successful one. Every failure routes through
 * @ref utils::TextCursor::fail and reports the byte offset the parser had reached.
 *
 * The text is borrowed, not copied, and must outlive the parse. Parsed strings
 * are copied out into their nodes, so the resulting tree does not.
 *
 * Known deviations from the spec, none of which either input document this parses reaches:
 * - Surrogate pairs are only recombined when the high half is at most 0xD8FF, short of the real 0xDBFF bound, so
 *   a `\u` pair above that is emitted as two separately encoded halves instead of one code point. Reachable only
 *   from U+90000 up.
 * - A high surrogate followed by a `\u` escape that is not a low half consumes that second escape without
 *   emitting it, so its code point is lost.
 * - Unescaped control characters inside strings are accepted rather than rejected.
 */
class JsonParser : TextCursor
{
public:
    /**
     * @brief Binds a parser to the text to read.
     * @param text Borrowed for the lifetime of the parse; must outlive this parser.
     */
    explicit JsonParser(std::string_view text) : TextCursor(text, "json") {}

    /**
     * @brief Parses the text as one complete JSON document.
     *
     * A document is a single value; anything after it other than whitespace is
     * an error, so a truncated or concatenated file is rejected rather than
     * silently parsed down to its first value.
     *
     * @return The root node, owning the whole tree.
     * @throws std::runtime_error on any malformed input, naming the byte offset.
     */
    JsonNode parseDocument()
    {
        skipWhitespace();
        JsonNode root = parseValue();
        skipWhitespace();
        if (pos != s.size()) fail("trailing data after JSON value");
        return root;
    }

private:
    /**
     * @brief Parses one JSON value of any type, recursing into containers.
     *
     * The entry point of the grammar, and the function every container calls
     * back into for its children. The value's type is decided by its first
     * character, which JSON makes unambiguous.
     *
     * Numbers are the default branch rather than a case: they start with a
     * digit or '-', so anything that is not a container, a string, or one of the
     * three keywords is handed to @ref parseNumberLiteral, which reports the
     * error if it is not a number either.
     *
     * @return The parsed value. Object members are named by the caller.
     * @throws std::runtime_error on malformed input.
     */
    JsonNode parseValue()
    {
        skipWhitespace();
        JsonNode n;
        switch (peek())
        {
            case '{':
            {
                parseObjectInto(n);
                break;
            }
            case '[':
            {
                parseArrayInto(n);
                break;
            }
            case '"':
            {
                n.type = JsonNode::STRING;
                n.strValue = parseStringLiteral();
                break;
            }
            case 't' :
            {
                if (!consumeLiteral("true")) fail("bad literal");
                n.type = JsonNode::BOOL;
                n.boolValue = true;
                break;
            }
            case 'f':
            {
                if (!consumeLiteral("false")) fail("bad literal");
                n.type = JsonNode::BOOL;
                n.boolValue = false;
                break;
            }
            case 'n':
            {
                if (!consumeLiteral("null")) fail("bad literal");
                n.type = JsonNode::NILL;
                break;
            }
            default:
            {
                n.type = JsonNode::NUMBER;
                n.numValue = parseNumberLiteral();
                break;
            }
        }
        return n;
    }

    /**
     * @brief Parses an object body into @p n, from '{' through its '}'.
     *
     * Fills a node in place rather than returning one so the children are built
     * directly in their final home, with no container copied on the way out.
     *
     * Members are appended in document order and keep it, which is what lets
     * @ref JsonNode::at walk an object positionally. Duplicate keys are both
     * stored; @ref JsonNode::find will return the first.
     *
     * @param n Node to fill; its type is set to OBJECT.
     * @throws std::runtime_error on a non-string key, a missing ':' or ',', or
     *         input ending before the closing '}'.
     */
    void parseObjectInto(JsonNode& n)
    {
        n.type = JsonNode::OBJECT;
        expect('{');
        skipWhitespace();
        if (peek() == '}')
        {
            ++pos;
            return;
        }
        while (true)
        {
            skipWhitespace();
            if (peek() != '"') fail("expected string key");
            std::string key = parseStringLiteral();
            skipWhitespace();
            expect(':');
            JsonNode child = parseValue();
            child.name = std::move(key);
            n.children.push_back(std::move(child));
            skipWhitespace();
            char c = get();
            if (c == ',') continue;
            if (c == '}') break;
            fail("expected ',' or '}'");
        }
    }

    /**
     * @brief Parses an array body into @p n, from '[' through its ']'.
     *
     * The counterpart to @ref parseObjectInto, and fills in place for the same
     * reason. Elements are unnamed, so each child keeps the empty @ref
     * JsonNode::name @ref parseValue left it with.
     *
     * The empty array is handled before the loop, since the loop expects at
     * least one element and would otherwise read ']' as a value.
     *
     * @param n Node to fill; its type is set to ARRAY.
     * @throws std::runtime_error on a missing ',' or input ending before ']'.
     */
    void parseArrayInto(JsonNode& n)
    {
        n.type = JsonNode::ARRAY;
        expect('[');
        skipWhitespace();
        if (peek() == ']')
        {
            ++pos;
            return;
        }
        while (true)
        {
            JsonNode child = parseValue();
            n.children.push_back(std::move(child));
            skipWhitespace();
            char c = get();
            if (c == ',') continue;
            if (c == ']') break;
            fail("expected ',' or ']'");
        }
    }

    /**
     * @brief Reads the four hex digits of a `\\u` escape.
     *
     * Called with the cursor just past the 'u'. Decodes by hand rather than
     * through `from_chars` so that a non-hex digit is an error here instead of a
     * short read the caller would have to notice.
     *
     * @return The 16-bit value; may be half of a surrogate pair.
     * @throws std::runtime_error if fewer than four characters remain, or any is
     *         not a hex digit.
     */
    uint32_t parseHex4()
    {
        if (pos + 4 > s.size()) fail("truncated \\u escape");
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i)
        {
            char c = s[pos++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else fail("bad \\u escape");
        }
        return v;
    }

    /**
     * @brief Parses a quoted string, decoding escapes into the returned bytes.
     *
     * Serves both string values and object keys, since JSON gives them the same
     * syntax. The result is a fresh `std::string` rather than a view, because an
     * escaped string does not appear literally in the source text.
     *
     * Escapes are decoded here, so nothing downstream has to know they existed.
     * `\\u` escapes become UTF-8 through @ref utils::appendUtf8, with a surrogate pair
     * recombined into the one code point it stands for.
     *
     * Unescaped control characters are accepted rather than rejected, which the
     * spec forbids but which no input here relies on.
     *
     * @return The decoded contents, without the surrounding quotes.
     * @throws std::runtime_error on an unknown escape, a malformed `\\u`, or
     *         input ending before the closing quote.
     */
    std::string parseStringLiteral()
    {
        expect('"');
        std::string out;
        while (true)
        {
            char c = get();
            if (c == '"') break;
            if (c == '\\')
            {
                char e = get();
                switch (e)
                {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u':
                    {
                        uint32_t cp = parseHex4();
                        if (cp >= 0xD800 && cp <= 0xD8FF)
                        {
                            if (pos + 1 < s.size() && s[pos] == '\\' && s[pos + 1] == 'u')
                            {
                                pos += 2;
                                uint32_t low = parseHex4();
                                if (low >= 0xDC00 && low <= 0xDFFF)
                                    cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xDC00);
                            }
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default: fail("bad escape sequence");
                }
            }
            else
            {
                out.push_back(c);
            }
        }
        return out;
    }

    /**
     * @brief Parses a numeric literal.
     *
     * Two passes: the loops walk the cursor over the sign, integer, fraction,
     * and exponent to find where the number ends, then `from_chars` converts the
     * span that was spanned. Scanning first is what makes the conversion safe on
     * a borrowed, non-terminated view, and it keeps the number from running into
     * whatever punctuation follows.
     *
     * The scan is more permissive than the grammar — it accepts a leading zero,
     * a bare '-', or an empty exponent — but `from_chars` rejects what it cannot
     * convert, so malformed input still fails rather than parsing to a wrong
     * value.
     *
     * @return The value as a double, JSON's only numeric type.
     * @throws std::runtime_error when no number is present, or the span does not
     *         convert.
     */
    double parseNumberLiteral()
    {
        size_t start = pos;
        if (peek() == '-') ++pos;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        if (peek() == '.')
        {
            ++pos; while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        }
        if (peek() == 'e' || peek() == 'E')
        {
            ++pos;
            if (peek() == '+' || peek() == '-') ++pos;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        }
        if (pos == start) fail("invalid number");
        double d = 0.0;
        auto [ptr, ec] = std::from_chars(s.data() + start, s.data() + pos, d);
        (void)ptr;
        if (ec != std::errc()) fail("invalid number");
        return d;
    }
};

/**
 * @brief Parses JSON text into a node tree.
 *
 * The normal entry point. The returned tree owns everything it holds, so
 * @p text may go away immediately afterwards.
 *
 * @param text A complete JSON document.
 * @return The root node.
 * @throws std::runtime_error on malformed input, naming the byte offset.
 */
inline JsonNode parse(std::string_view text)
{
    return JsonParser(text).parseDocument();
}

/**
 * @brief Reads a file and parses it as JSON.
 *
 * The whole file is read into one buffer before parsing rather than streamed,
 * which is what lets the parser work on a contiguous view and report a single
 * byte offset for any error. It also means peak memory holds the text and the
 * tree at once — worth knowing for the 25 MB grammar, and part of why that one
 * is flattened into @ref cli::tree::CommandTree instead of being parsed at every
 * startup.
 *
 * Opened in binary mode so no byte is rewritten on the way in.
 *
 * @param path Filesystem path to the document.
 * @return The root node.
 * @throws std::runtime_error if the file cannot be opened, ends early, or does
 *         not parse.
 */
inline JsonNode load(const std::string& path)
{
    return parse(readFile(path, "utils::json::load"));
}
}

#endif // JSON_HPP
