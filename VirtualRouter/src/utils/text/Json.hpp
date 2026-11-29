/**
 * @file Json.hpp
 * @brief A small JSON tree with a builder, plus the functions that parse and write it.
 * @ingroup UTILS
 */

#ifndef JSON_HPP
#define JSON_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <stdexcept>
#include <type_traits>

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
     * @return A view of the string.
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
     * @return The number.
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
     * @return The bool.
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
     *
     * @return The count; 0 for a scalar.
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
     * @return The child.
     *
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
     * @return The child.
     *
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
     * @param key Member name.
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
     * @param key Member name.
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
     * @param key Member name.
     *
     * @return The member.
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
     *
     * @return Iterator to the first child.
     */
    std::vector<JsonNode>::const_iterator begin() const { return children.begin(); }

    /// @brief The end of the const child range begin() starts.
    std::vector<JsonNode>::const_iterator end()   const { return children.end(); }

    /**
     * @brief Mutable iteration over children, in document order.
     *
     * For editing each child in place through @ref set or @ref push; assigning
     * a whole node through the iterator would overwrite a member's @ref name.
     *
     * @return Iterator to the first child.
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
     * @return The JSON text.
     */
    std::string dump(int indent = -1) const;
};

/**
 * @brief Appends @p text to @p out as a quoted, escaped JSON string.
 *
 * The named escapes (`"`, `\\`, and the control characters JSON names) are written as their short form; any other byte
 * below 0x20 becomes a `\u00xx` escape. Bytes at or above 0x80 pass through unescaped, since they are already UTF-8.
 *
 * @param out  The text to append to.
 * @param text The text to quote and escape.
 */
void appendQuoted(std::string& out, std::string_view text);

/**
 * @brief Parses JSON text into a node tree.
 *
 * The normal entry point. The returned tree owns everything it holds, so
 * @p text may go away immediately afterwards.
 *
 * Known deviations from the spec, none of which either input document this parses reaches:
 * - A high surrogate followed by a `\u` escape that is not a low half consumes that second escape without
 *   emitting it, so its code point is lost.
 * - Unescaped control characters inside strings are accepted rather than rejected.
 * - A number may have leading zeros, or stop right after a `.`, an `e` or its sign (`1.`, `1e+`).
 *
 * @param text A complete JSON document.
 * @return The root node.
 * @throws std::runtime_error on malformed input, naming the byte offset.
 */
JsonNode parse(std::string_view text);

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
JsonNode load(const std::string& path);
}

#endif // JSON_HPP
