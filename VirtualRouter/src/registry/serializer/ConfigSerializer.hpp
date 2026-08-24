/**
 * @file ConfigSerializer.hpp
 * @brief Walks a live registry tree and writes it back out as CLI text.
 * @ingroup CONFIG_SERIALIZER
 *
 * @defgroup CONFIG_SERIALIZER Configuration Serializer
 * @ingroup CONFIG
 * @brief Reconstructs CLI command text from live registry state (the "show running-config" direction).
 *
 * The inverse of the CLI executor: where @ref cli::execution::Executor turns a
 * parsed line into a config write, this turns the config back into lines that
 * would produce it. It drives off the same generic field-visitation machinery
 * the grammar generator and the executor already use -- @c SubRegistry::visit,
 * @ref config::visitField, @c RegistryTable.hpp's registry list -- so it needs
 * no per-protocol code: adding a registry to REGISTRY_ID_LIST is enough for its
 * fields to serialize.
 *
 * ## What gets printed
 * Only fields whose accessor reports @c overridden() (state == CANNED): an
 * inherited or still-default field is exactly what running-config omits on a
 * real router, and printing every field's default would make the output
 * useless as a diff or a record of intent. A field's canonical spelling comes
 * from @ref CommandPathIndex, not from the node that actually wrote it, so two
 * sessions that configured the same thing two different ways serialize
 * identically -- see the CommandPath.hpp doc for why.
 *
 * ## What gets printed for a tuple
 * @c ListField / @c LIST_FIELD_CB tuple lists (OSPF area ranges, networks,
 * summary addresses) print one line per vector entry, and a scalar field
 * whose stored value is itself a tuple schema (distribute-list, table-map,
 * OspfQueueDepth) prints the same way minus the vector -- both go through
 * @ref writeTupleLine, member by member in declared order via TupleSchema.
 * A bool member is a bare keyword (present only when true, the write side's
 * "named means true" convention -- see TupleStaging.hpp); an unset optional
 * member is skipped outright; an enum member's keyword already names its
 * value, the way a plain enum-change command's does.
 *
 * ## Owned-list fields: sub-mode nesting vs. flat, key-restating lines
 * An owned-list field (areas, BGP neighbors, VRFs, ...) is a child registry
 * per key. Real Cisco config prints it one of two ways depending on whether
 * that child registry ever got its own grammar mode:
 * - A genuine sub-mode (BGP's neighbor sub-mode, `router ospf 1` itself as
 *   Ospf's own mode) prints a one-time header line for the key, then the
 *   child's own fields indented underneath, unqualified -- @c serializeOwnedList's
 *   original shape.
 * - A registry reached only by a mid-command rescope, with no mode of its own
 *   (OSPF's `area <N>`: every `range`/`stub`/... command is one full line
 *   typed at the `router ospf` prompt, restating the area number -- there is
 *   no separate `(config-router-area)#`) prints flat instead: each of the
 *   child's own lines restates the owning field's words and the key, with no
 *   indentation and no shared header line, because that is what the grammar
 *   requires to reparse it -- an indented `area stub` with no leading `area 1`
 *   is not a command this grammar accepts.
 *
 * @ref CommandPathIndex::hasOwnMode tells the two apart, from the same walk
 * that builds the path table: a mode declaring @c registryId for a registry
 * makes it the first kind, and the absence of any such mode makes it the second.
 *
 * ## What is not yet handled
 * - Deferred/resolver fields (see grammar-variable-args): the field's value
 *   was supplied by whichever command resolved it, not the one that named the
 *   key, so its canonical path is not simply "the node bound to this configId".
 *
 * An @c InterfaceKey (an owned-list key) does print, via @c formatValue --
 * its two CLI tokens ("GigabitEthernet", "0/1") joined by a space, since the
 * one-token-per-line-element model here has no problem with a "word" that
 * happens to contain a space in the printed line.
 */

#ifndef CONFIG_SERIALIZER_CONFIG_SERIALIZER_HPP
#define CONFIG_SERIALIZER_CONFIG_SERIALIZER_HPP

#include <algorithm>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#include <EnumBitMap.hpp>

#include "registry/RegistryTable.hpp"
#include "registry/FieldAccessor.hpp"
#include "registry/TupleSchema.hpp"
#include "registry/serializer/CommandPath.hpp"
#include "registry/serializer/ConfigWriter.hpp"
#include "registry/serializer/ValueFormat.hpp"

namespace config::serializer
{
/// @brief True for a value stored as a raw std::tuple, i.e. a ValueField's unwrapped storage.
template <typename T>
inline constexpr bool isStdTupleV = false;
template <typename... Ts>
inline constexpr bool isStdTupleV<std::tuple<Ts...>> = true;

/// @brief True for std::optional<T>; a local copy rather than a pull on cli/execution's, which
/// this layer should not depend on -- config is beneath cli, not beside it.
namespace rt
{
template <typename T>
struct IsOptional : std::false_type {};
template <typename T>
struct IsOptional<std::optional<T>> : std::true_type {};
}

/**
 * @brief True when @p T needs TupleSchema/tuple handling this serializer does not yet do,
 * covering a field storing the schema type directly -- ValueField, ListField's element, or
 * AtomicField/OptionalAtomicField -- and, as a safe fallback, any value @c formatValue has
 * no overload for, e.g. the registry's own `nullptr_t` TODO placeholders.
 */
template <typename T>
concept SerializableScalar = requires(const T& v) { formatValue(v); };

/**
 * @brief Drives the walk over one registry instance and its children.
 *
 * Stateless apart from the index and writer it was constructed with, so one
 * instance can serialize as many registry trees as asked -- the global
 * registry, then each VRF's, with nothing to reset between them.
 */
class ConfigSerializer
{
public:
    ConfigSerializer(const CommandPathIndex& index, ConfigWriter& writer)
        : index(index), writer(writer)
    {}

    /**
     * @brief Serializes every overridden field of @p reg, recursing into child scopes.
     *
     * @tparam ENUM Field enum of @p reg's registry type; drives which
     *              REGISTRY_ID_LIST entry supplies configId's registry half.
     */
    template <typename ENUM, typename Registry>
    void serialize(Registry& reg)
    {
        constexpr uint16_t regId = config::registryIdV<ENUM>;
        constexpr size_t count = config::registrySlotsV<ENUM>;

        for (size_t i = 0; i < count; ++i)
        {
            reg.visit(i, [&](auto&& accessor)
            {
                serializeField<ENUM>(regId, static_cast<uint32_t>(i), accessor);
            });
        }
    }

private:
    template <typename ENUM, typename Accessor>
    void serializeField(uint16_t regId, uint32_t fieldIdx, Accessor&& accessor)
    {
        using Visited = std::remove_cvref_t<Accessor>;
        const uint32_t configId = cli::tree::CommandNode::packConfig(regId, fieldIdx);

        if constexpr (config::IsRefContainer<Visited>)
        {
            // A REGISTRY_CONTAINER is always live; there is no "unconfigured"
            // state to test, so it recurses unconditionally. Its own fields
            // decide what, if anything, actually prints underneath it.
            recurseContainer(accessor);
        }
        else if constexpr (requires { typename Visited::Field; })
        {
            using Field = typename Visited::Field;

            if constexpr (config::IsAtomicField<Field> || config::IsOptionalAtomicField<Field>
                          || config::IsValueField<Field>)
            {
                serializeScalar<ENUM>(configId, accessor);
            }
            else if constexpr (config::IsListField<Field>)
            {
                serializeListField<ENUM>(configId, accessor);
            }
            else if constexpr (config::IsOwnedListField<Field>)
            {
                serializeOwnedList<ENUM>(configId, accessor);
            }
        }
    }

    /// @brief A container field's registry is entered unconditionally; its fields gate themselves.
    template <typename Accessor>
    void recurseContainer(Accessor& accessor)
    {
        using Registry = std::remove_cvref_t<decltype(accessor)>;
        using ChildEnum = typename Registry::type;
        if constexpr (config::isRegisteredV<ChildEnum>)
            serialize<ChildEnum>(accessor);
    }

    /**
     * @brief Prints one line for a scalar field that has been explicitly set.
     *
     * A bitmap-valued atomic field is a run of member keywords rather than one
     * value, so it is split out before the generic "path + value" case below.
     */
    template <typename ENUM, typename Accessor>
    void serializeScalar(uint32_t configId, Accessor& accessor)
    {
        if (!accessor.overridden()) return;

        using Value = std::remove_cvref_t<decltype(accessor.load())>;

        if constexpr (types::isEnumBitMapV<Value>)
        {
            serializeBitMap(configId, accessor.load());
        }
        else if constexpr (isStdTupleV<Value> || config::hasTupleSchemaV<Value>)
        {
            // A field whose stored value is a tuple schema (distribute-list,
            // table-map, OspfQueueDepth, ...), either as a ValueField's
            // unwrapped std::tuple or an Atomic/OptionalAtomicField storing
            // the schema type directly. Same member-by-member printing a
            // ListField's element gets, minus the vector -- one line, not one
            // per entry.
            std::vector<std::string> line;
            writeTupleLine(configId, accessor.load(), line);
            if (!line.empty()) emitLine(std::move(line));
        }
        else if constexpr (!std::is_same_v<Value, bool> && !SerializableScalar<Value>)
        {
            // No formatValue overload exists for this type -- a registry's
            // own placeholder type (e.g. the `nullptr_t` TODO fields) rather
            // than a real scalar. Nothing to print until it is given a real
            // type and a formatValue overload. Checked ahead of bool
            // specifically: formatValue(bool) is a deliberate =delete (a bool
            // field is a bare keyword, not a "true"/"false" token), which
            // would otherwise read as "unformattable" and fall in here too,
            // silently dropping every bool field.
        }
        else if constexpr (std::is_enum_v<Value> && config::hasEnumSchemaV<Value>)
        {
            // An enum-valued field is indexed per member (walk() keys each
            // enum-change node by which member it names, same as a tuple's
            // enum member), never as a single (configId, NONE, NONE) entry --
            // a plain lookup() would find nothing here. The member's own leaf
            // keyword already names the value, so nothing else is appended.
            CommandWords words = index.lookupEnumMember(configId, static_cast<uint16_t>(accessor.load()));
            if (words.words.empty()) return;

            emitLine(std::vector<std::string>(words.words.begin(), words.words.end()));
        }
        else
        {
            CommandWords words = index.lookup(configId);
            if (words.words.empty()) return;

            std::vector<std::string> line(words.words.begin(), words.words.end());

            if constexpr (std::is_same_v<Value, bool>)
            {
                // A bool field's path already spells the "on" keyword (e.g.
                // "shutdown"); a false value is what `no <path>` would set, so
                // the negation keyword is prepended rather than appending
                // "false".
                if (!accessor.load())
                    line.insert(line.begin(), "no");
            }
            else
            {
                line.push_back(formatValue(accessor.load()));
            }

            emitLine(std::move(line));
        }
    }

    /// @brief One flag keyword per set bit, joined onto the one line that sets them together.
    template <typename BitMap>
    void serializeBitMap(uint32_t configId, BitMap bits)
    {
        using Enum = typename BitMap::Enum;
        std::vector<std::string> line;

        for (size_t i = 0; i < static_cast<size_t>(Enum::COUNT); ++i)
        {
            if (!bits.test(static_cast<Enum>(i))) continue;

            CommandWords words = index.lookupEnumMember(configId, static_cast<uint16_t>(i));
            if (words.words.empty()) continue;

            if (line.empty())
                line.assign(words.words.begin(), words.words.end());
            else
                line.emplace_back(words.words.back());
        }

        if (!line.empty()) emitLine(std::move(line));
    }

    /**
     * @brief Prints one line per entry of a list field.
     *
     * A tuple-schema element (OSPF ranges, networks, ...) prints member by
     * member via @ref writeTupleLine. A plain-value element (an interface, a
     * route-map name, ...) has no members to name -- the field's own path is
     * the whole line, plus the one formatted value.
     *
     * `readEach` holds the field's mutex for the walk, same as the executor's
     * own reads -- there is no snapshot-then-print step, since a line is built
     * and handed to the writer per element with the lock still held.
     */
    template <typename ENUM, typename Accessor>
    void serializeListField(uint32_t configId, Accessor& accessor)
    {
        using Element = typename Accessor::Field::element;

        if constexpr (config::hasTupleSchemaV<Element>)
        {
            accessor.readEach([&](const auto& element)
            {
                std::vector<std::string> line;
                writeTupleLine(configId, element, line);
                if (!line.empty()) emitLine(std::move(line));
            });
        }
        else if constexpr (SerializableScalar<Element>)
        {
            CommandWords words = index.lookup(configId);
            if (words.words.empty()) return;

            accessor.readEach([&](const auto& element)
            {
                std::vector<std::string> line(words.words.begin(), words.words.end());
                line.push_back(formatValue(element));
                emitLine(std::move(line));
            });
        }
        // An element with no formatValue overload (a registry's own
        // placeholder type) is skipped, same as an unformattable plain scalar
        // field is.
    }

    /**
     * @brief Appends one tuple's members to @p line in declared order, via TupleSchema.
     *
     * Shared by a tuple-list entry and a scalar field storing a tuple schema
     * directly -- the two differ only in whether there is a vector around the
     * tuple, not in how one tuple prints. Left empty when every member is
     * absent (default bool, unset optional), so the caller can skip the line
     * outright rather than write a bare mode-less keyword run.
     *
     * Every member's own CommandPathIndex lookup returns its *whole* path
     * back to the mode root, which restates the field's own keywords (e.g.
     * "range" plus whatever precedes the member fork) once per member --
     * @c prefixLen is how many of those leading words this line has already
     * committed to, established by the first member that prints anything, so
     * a later member only contributes what is new past that point (its own
     * keyword, if any, then its value). Members that print nothing (an unset
     * optional, a false bool) never observe or move prefixLen.
     */
    template <typename Tuple>
    void writeTupleLine(uint32_t configId, const Tuple& tup, std::vector<std::string>& line)
    {
        size_t prefixLen = 0;
        [&]<std::size_t... Is>(std::index_sequence<Is...>)
        {
            (appendTupleMember<Tuple, Is>(configId, tup, line, prefixLen), ...);
        }(std::make_index_sequence<std::tuple_size_v<config::TupleBaseOf<Tuple>>>{});
    }

    /// @brief Appends member @p I of @p tup to @p line, or nothing if it carries no value to show.
    template <typename Tuple, std::size_t I>
    void appendTupleMember(uint32_t configId, const Tuple& tup, std::vector<std::string>& line, size_t& prefixLen)
    {
        const auto& elem = std::get<I>(tup);
        using Elem = std::remove_cvref_t<decltype(elem)>;
        constexpr uint16_t member = static_cast<uint16_t>(I);

        if constexpr (std::is_same_v<Elem, bool>)
        {
            // A bool member is named by being present at all -- see
            // TupleStaging.hpp's writeTupleMember. An unset (false) member
            // contributes nothing, the way the whole tuple's own bool fields do.
            if (!elem) return;
            appendWords(index.lookupTupleMember(configId, member), line, prefixLen);
        }
        else if constexpr (rt::IsOptional<Elem>::value)
        {
            if (!elem.has_value()) return;
            appendValueMember(configId, member, *elem, line, prefixLen);
        }
        else if constexpr (std::is_enum_v<Elem> && config::hasEnumSchemaV<Elem>)
        {
            // The keyword alone names the value, the way a plain enum-change
            // command's leaf word does -- no value token follows it.
            CommandWords words = index.lookupTupleEnumMember(
                configId, member, static_cast<uint16_t>(elem));
            appendWords(words, line, prefixLen);
        }
        else
        {
            appendValueMember(configId, member, elem, line, prefixLen);
        }
    }

    /// @brief Appends a value-carrying member: its keyword(s), then the formatted value.
    template <typename T>
    void appendValueMember(uint32_t configId, uint16_t member, const T& value,
                            std::vector<std::string>& line, size_t& prefixLen)
    {
        if constexpr (SerializableScalar<T>)
        {
            CommandWords words = index.lookupTupleMember(configId, member);
            if (words.words.empty()) return;
            appendWords(words, line, prefixLen);
            line.push_back(formatValue(value));
        }
        // A member with no formatValue overload (a registry's own placeholder
        // type) is skipped, same as an unformattable plain scalar field is.
    }

    /**
     * @brief Appends the words a member's path adds beyond the line's established shared prefix.
     *
     * The first call with any words establishes prefixLen as that member's
     * whole path length -- there is nothing shared yet to skip. Every later
     * member's path is expected to agree with the line on those first
     * prefixLen words (they name the same field up to where members
     * diverge), so only the words past that point are new.
     */
    static void appendWords(const CommandWords& words, std::vector<std::string>& line, size_t& prefixLen)
    {
        if (words.words.empty()) return;

        if (line.empty())
        {
            line.assign(words.words.begin(), words.words.end());
            prefixLen = words.words.size();
            return;
        }

        const size_t skip = std::min(prefixLen, words.words.size());
        line.insert(line.end(), words.words.begin() + static_cast<ptrdiff_t>(skip), words.words.end());
    }

    /**
     * @brief Recurses into every child of an owned-list field (areas, neighbors, VRFs, ...).
     *
     * Two shapes, chosen by @ref CommandPathIndex::hasOwnMode -- see the file
     * doc's "Owned-list fields" section for why they have to differ:
     * - A genuine sub-mode: one header line for the key, then the child's own
     *   fields indented underneath via ConfigWriter::Scope, unqualified.
     * - No mode of its own: no header line, no indentation. Each of the
     *   child's own lines is instead prefixed with this field's words plus
     *   the key, so it reparses as the single grammar-required line
     *   ("area 1 stub", not an indented "stub" under a bare "area 1").
     */
    template <typename ENUM, typename Accessor>
    void serializeOwnedList(uint32_t configId, Accessor& accessor)
    {
        using Field = typename Accessor::Field;
        using ChildRegistry = typename Field::type;
        using ChildEnum = typename ChildRegistry::type;

        if constexpr (!config::isRegisteredV<ChildEnum>) return;

        CommandWords words = index.lookup(configId);
        if (words.words.empty()) return;

        const bool nested = index.hasOwnMode(config::registryIdV<ChildEnum>);

        for (auto& [key, child] : accessor.get())
        {
            std::vector<std::string> prefix(words.words.begin(), words.words.end());
            prefix.push_back(keyToString(key));

            if (nested)
            {
                // A nested child prints in its own indented block, which
                // needs no restated prefix of its own -- true regardless of
                // whether this call is itself already inside a flat (no-own-
                // mode) owned-list's prefix, so that outer prefix is cleared
                // for the header line and the nested recursion alike.
                auto savedPrefix = std::move(linePrefix);
                auto savedShared = linePrefixShared;
                linePrefix.clear();
                linePrefixShared = 0;

                emitLine(prefix);
                {
                    ConfigWriter::Scope s = writer.scope();
                    serialize<ChildEnum>(*child);
                }

                linePrefix = std::move(savedPrefix);
                linePrefixShared = savedShared;
            }
            else
            {
                // No mode of its own: the child's own commands are children
                // of this same rescoping node, in this same tree, so a
                // child field's own resolved path already restates this
                // field's words (words.words -- "area", not the key, since
                // the key rides an unnamed placeholder) ahead of its own
                // keyword. sharedLen tells emitLine how much of that leading
                // restatement to drop before splicing in the full
                // "area 1" prefix, so "area" is not duplicated.
                auto savedPrefix = std::move(linePrefix);
                auto savedShared = linePrefixShared;
                linePrefix = std::move(prefix);
                linePrefixShared = words.words.size();
                serialize<ChildEnum>(*child);
                linePrefix = std::move(savedPrefix);
                linePrefixShared = savedShared;
            }
        }
    }

    /// @brief formatValue already covers strings, integers and every key type below; kept as
    /// its own name since a key is conceptually different from a field's value even though
    /// today it dispatches the same way.
    template <typename K>
    static std::string keyToString(const K& k)
    {
        return formatValue(k);
    }

    /**
     * @brief Routes every printed line through the flat-owned-list prefix, when one is set.
     *
     * Every producer in this class (scalar, bitmap, tuple, list) funnels its
     * finished line through here instead of calling writer.line() directly,
     * so a flat (non-nested) owned-list child's lines all pick up the
     * enclosing field-plus-key words without each producer needing to know
     * it is inside one. Nested sub-mode printing never sets linePrefix, so
     * this is a no-op there -- the existing indentation carries the context
     * instead.
     *
     * A child field's own path already restates the owned-list field's own
     * words ("area", not the key -- see serializeOwnedList), since it is
     * resolved from the very same rescoped grammar node. linePrefixShared is
     * how many of @p line's leading words are exactly that restatement, so
     * they are dropped before linePrefix (the full "area 1") is spliced in,
     * the same shared-prefix trick @ref appendWords uses for tuple members.
     */
    void emitLine(std::vector<std::string> line)
    {
        if (linePrefix.empty())
        {
            writer.line(line);
            return;
        }

        const size_t skip = std::min(linePrefixShared, line.size());
        line.erase(line.begin(), line.begin() + static_cast<ptrdiff_t>(skip));
        line.insert(line.begin(), linePrefix.begin(), linePrefix.end());
        writer.line(line);
    }

    const CommandPathIndex& index;
    ConfigWriter& writer;
    std::vector<std::string> linePrefix;
    size_t linePrefixShared = 0;
};
}

#endif // CONFIG_SERIALIZER_CONFIG_SERIALIZER_HPP
