/**
 * @file Sources.hpp
 * @brief Where a show's lists come from: the lists built on request, the ones readable by row, and the typed arguments.
 * @ingroup SHOW
 */

#ifndef SHOW_SOURCES_HPP
#define SHOW_SOURCES_HPP

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace show
{
struct FlatTarget;

/**
 * @brief The lists a show's props build on request, kept so each is built once however many props are read from it.
 * @ingroup SHOW
 *
 * A stat can offer a list as a member function (`routes()`, `networks(@1)`), which builds the whole list each time it
 * is called, holding an RCU guard for every entry it points at. A show reads a dozen props from such a list and the
 * binding asks for the list again for each, so the list was built a dozen times and the guards were taken a dozen times
 * over. Here the first call is kept and every later prop of the same list is read from it; clear() lets it go, which
 * is when the guards are released.
 */
class ProviderCache
{
public:
    /**
     * @brief The list @p member of @p owner builds, built by @p make the first time it is asked for.
     *
     * @tparam R Type the list is built as.
     * @param owner    The stat the member belongs to.
     * @param member   Token hash of the member's name.
     * @param argument The `@N` text it is called with, or nothing.
     * @param make     Builds it: an optional holding it, or empty when the member could not be called (its parameter was not typed).
     * @return The list, or null when it was not called.
     */
    template <typename R, typename Make>
    R* obtain(const void* owner, uint32_t member, std::optional<std::string_view> argument, Make&& make)
    {
        for (Entry& e : entries)
            if (e.owner == owner && e.member == member && e.hasArgument == argument.has_value() && (!argument || e.argument == *argument))
                return static_cast<R*>(e.held.get());

        std::optional<R> built = make();
        Entry entry{owner, member, argument.has_value(), argument ? std::string(*argument) : std::string()};
        if (built) entry.held = {new R(std::move(*built)), [](void* list) { delete static_cast<R*>(list); }};
        entries.push_back(std::move(entry));
        return static_cast<R*>(entries.back().held.get());
    }

    /// @brief Lets every list go.
    void clear() { entries.clear(); }

private:
    struct Entry
    {
        const void* owner;
        uint32_t member;
        bool hasArgument;
        std::string argument;
        std::unique_ptr<void, void(*)(void*)> held{nullptr, nullptr}; ///< The list, freed by a function that knows its type.
    };

    std::vector<Entry> entries;
};

/// @brief How to read one data-member or getter prop straight from a child stat, without making a Value for it.
struct PropReaders
{
    using Reader = void (*)(const void* child, std::string& out);
    using LenFn = size_t (*)(const void* child);   ///< The length of the text, without making it; SIZE_MAX when it holds a newline.
    using TruthFn = bool (*)(const void* child);   ///< Whether the text is true, without making it.

    Reader read = nullptr;        ///< Appends the prop's text; null when the prop cannot be read by row.
    LenFn length = nullptr;
    TruthFn truth = nullptr;
    bool truthPlain = false;      ///< The truth is a data member, not a getter, so reading it has no side effect.
};

/**
 * @brief A stat's list of children, readable one child at a time.
 *
 * Lets a table row take a prop straight from its child into the cell, with no column of that prop made first.
 */
struct RowSource
{
    const void* kids = nullptr;                 ///< The list itself, in the providers or the stat; valid until the providers are released.
    size_t count = 0;                           ///< How many children it holds.
    const void* (*at)(const void* kids, size_t index) = nullptr; ///< Child @p index of it.
    PropReaders (*readers)(uint32_t tok) = nullptr; ///< The readers of prop @c tok of a child, empty when it is not a plain member.
    bool (*shadowed)(uint32_t tok) = nullptr;   ///< True when the stat that owns the list declares @c tok itself, which then wins.
};

/// @brief The lists a show reads by row, by the name of the list.
using RowSources = std::unordered_map<uint32_t, RowSource>;

/**
 * @brief The values typed on the line, and which of them each prop the format called was handed.
 * @ingroup SHOW
 *
 * `${networks(@1)}` calls the prop `networks` with the first typed value. The call is recorded under the prop's name so
 * that the rows of the list it returns, which the interpreter reads by that same name, are fetched from the same call.
 */
struct CallArgs
{
    ProviderCache* providers = nullptr;                    ///< Where a prop that builds its list on every call keeps the one it built; null to build each time.

    std::span<const std::string> values;                   ///< The typed values; `@1` is values[0].
    const std::unordered_map<uint32_t, int>* calls = nullptr; ///< Prop name -> the `@N` it was called with.
    RowSources* rows = nullptr;                            ///< Where a list of children says it can be read by row; null when nothing reads by row.
    FlatTarget* flat = nullptr;                            ///< Where the fetched value may be put as a flat column; null when it may not.

    /// @brief The text prop @p prop was called with; nothing when it was called with none or that position was not typed.
    std::optional<std::string_view> of(uint32_t prop) const
    {
        if (!calls) return std::nullopt;
        const auto it = calls->find(prop);
        if (it == calls->end() || it->second < 1 || static_cast<size_t>(it->second) > values.size()) return std::nullopt;
        return std::string_view(values[static_cast<size_t>(it->second) - 1]);
    }
};
}

#endif // SHOW_SOURCES_HPP
