/**
 * @file ShowStructure.h
 * @brief Records the structure a show format declares into a JSON document while the text is rendered.
 * @ingroup SHOW
 */

#ifndef SHOW_STRUCTURE_H
#define SHOW_STRUCTURE_H

#include <string>
#include <string_view>
#include <vector>

#include "ShowJson.h"

namespace show
{
/**
 * @brief Turns what the interpreter renders into JSON: sections and repeats become objects and arrays, entries and cells become fields.
 * @ingroup SHOW
 *
 * Every call does nothing when no document is attached, so the interpreter reports each event once and never asks
 * whether a document is wanted. A key is the element's label, else one made with jsonKeyOf() from the text it was given.
 *
 * The calls that open an object or array return a Scope; the container stays open until the Scope is destroyed, so the
 * nesting of the document follows the nesting of the interpreter's own calls.
 */
class StructureRecorder
{
public:
    /// @brief Closes the object or array it opened when it goes out of scope; move-only so it closes exactly once.
    class Scope
    {
    public:
        explicit Scope(JsonBuilder* document = nullptr) : document(document) {}
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
        Scope(Scope&& other) noexcept : document(other.document) { other.document = nullptr; }
        ~Scope() { if (document) document->end(); }

    private:
        JsonBuilder* document;
    };

    /// @brief While one lives, the recorder writes nothing; the previous state returns when it is destroyed.
    class Mute
    {
    public:
        explicit Mute(StructureRecorder& recorder) : recorder(recorder), was(recorder.muted) { recorder.muted = true; }
        Mute(const Mute&) = delete;
        Mute& operator=(const Mute&) = delete;
        ~Mute() { recorder.muted = was; }
    private:
        StructureRecorder& recorder;
        bool was;
    };

    /// @param document Where the structure is written; null (the default) makes every call a no-op.
    explicit StructureRecorder(JsonBuilder* document = nullptr) : document(document) {}

    /**
     * @brief Opens an object for a section.
     *
     * A section with neither a label nor a title (nothing to derive a key from) is not recorded, and its content lands
     * in the enclosing object.
     *
     * @param label Explicit key from the format; wins over the title.
     * @param title The section's heading text, from which a key is made when there is no label.
     * @return The scope that keeps the object open.
     */
    Scope section(std::string_view label, std::string_view title);

    /**
     * @brief Records one key/value entry of a kv block.
     *
     * @param label Explicit key from the format; wins over @p key.
     * @param key   The entry's displayed key text, from which a key is made when there is no label.
     * @param value The entry's value text.
     */
    void entry(std::string_view label, std::string_view key, std::string_view value);

    /// @brief True when a document is attached, so the calls below record something.
    bool active() const noexcept { return document != nullptr && !muted; }

    /// @brief Records a line of free text under "lines" in the open object; blank lines are dropped.
    void line(std::string_view text);

    /**
     * @brief Opens an array of row objects for a table and forgets the previous table's columns.
     *
     * @param label Explicit key; "table" when empty.
     * @return The scope that keeps the array open.
     */
    Scope table(std::string_view label);

    /**
     * @brief Declares the next column of the table, in display order.
     *
     * A hidden column keeps its place, so later cells still line up, but writes no field.
     *
     * @param label   Explicit key; wins over @p title.
     * @param title   The column's header text, from which a key is made when there is no label.
     * @param visible False for a column the format hides.
     */
    void column(std::string_view label, std::string_view title, bool visible);

    /**
     * @brief Opens an object for one table row; the cell() calls that follow fill its columns in order.
     * @return The scope that keeps the row open.
     */
    Scope row();

    /// @brief Records the next cell of the row under the next column's key; nothing is written for a hidden or unnamed column.
    void cell(std::string_view text);

    /// @brief Skips the next column of the row without writing a field, for a cell the format left out.
    void omittedCell();

    /**
     * @brief Opens an array for a repeat or list.
     *
     * @param label Explicit key; "items" when empty.
     * @return The scope that keeps the array open.
     */
    Scope array(std::string_view label);

    /// @brief Opens an object for one iteration of a repeat; its content is whatever the iteration records.
    Scope item();

    /// @brief Records one scalar element of a list.
    void element(std::string_view text);

private:
    struct Column
    {
        std::string key;
        bool visible = true;
    };

    JsonBuilder* document;
    bool muted = false;          ///< True inside an empty state, where the empty array already says there is nothing.
    std::vector<Column> columns; ///< The columns of the table being rendered, in order.
    size_t nextCell = 0;         ///< The next cell of the current row.
};
}

#endif // SHOW_STRUCTURE_H
