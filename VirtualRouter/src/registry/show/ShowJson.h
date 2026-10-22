/**
 * @file ShowJson.h
 * @brief The JSON document a show renders into, alongside its text.
 * @ingroup SHOW
 */

#ifndef SHOW_JSON_H
#define SHOW_JSON_H

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace show
{
/**
 * @brief Turns arbitrary text into a JSON key.
 *
 * Keeps letters and digits, lowercases them and joins each run with a single '-', so "Q Cnt" becomes "q-cnt".
 *
 * @param text Any text, such as a column header.
 * @return The key, or an empty string when the text has no letters or digits.
 */
std::string jsonKeyOf(std::string_view text);

/**
 * @brief Builds one JSON document from the structure a show format declares.
 * @ingroup SHOW
 *
 * Objects and arrays are opened and closed in strict nesting, and scalars are added to whichever is open. The root
 * is an object that exists from construction and is never closed. A scalar is typed from its text: a plain decimal
 * number is a JSON number and "true"/"false" are booleans, so show text needs no separate typing pass.
 */
class JsonBuilder
{
public:
    JsonBuilder();

    /**
     * @brief Opens an object and makes it the target of later calls.
     *
     * @param key Member name when the open node is an object; ignored when it is an array, where the object is a new element.
     */
    void beginObject(std::string_view key);

    /**
     * @brief Opens an array and makes it the target of later calls.
     * @param key Member name when the open node is an object; ignored when it is an array, where the array is a new element.
     */
    void beginArray(std::string_view key);

    /// @brief Closes the object or array opened last, returning to its parent.
    void end();

    /**
     * @brief Adds a scalar member to the open object.
     *
     * @param key  Member name.
     * @param text Value as text; it is written as a number or boolean when it reads as one, otherwise as a string.
     */
    void field(std::string_view key, std::string_view text);

    /**
     * @brief Adds a line of free text, for output that has no field structure.
     * @param text The line, appended to the open object's "lines" array.
     */
    void line(std::string_view text);

    /**
     * @brief Adds a scalar element to the open array.
     * @param text Value as text, typed as in field().
     */
    void element(std::string_view text);

    /**
     * @brief Serializes the document.
     *
     * @param pretty Indent the output; false gives a single compact line.
     * @return The JSON text.
     */
    std::string str(bool pretty = true) const;

private:
    enum class Type { OBJECT, ARRAY, STRING, NUMBER, BOOL, NUL };

    struct Node
    {
        Type type = Type::NUL;
        std::string text;
        std::vector<std::pair<std::string, Node>> members; ///< An object's members; an array's elements with empty keys.
    };

    static Node scalar(std::string_view text);
    Node& add(std::string_view key, Node node);
    static void write(const Node& node, std::string& out, bool pretty, size_t depth);

    Node rootNode;
    std::vector<Node*> open;
};
}

#endif // SHOW_JSON_H
