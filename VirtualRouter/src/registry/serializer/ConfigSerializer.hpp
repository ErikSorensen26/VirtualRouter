/**
 * @file ConfigSerializer.hpp
 * @brief Walks a live registry tree and writes it back out as CLI text.
 * @ingroup CONFIG_SERIALIZER
 *
 * @defgroup CONFIG_SERIALIZER Configuration Serializer
 * @ingroup CONFIG
 * @brief Reconstructs CLI command text from live registry state (the "show running-config" direction).
 */

#ifndef CONFIG_SERIALIZER_CONFIG_SERIALIZER_HPP
#define CONFIG_SERIALIZER_CONFIG_SERIALIZER_HPP

#include <iostream>

#include <algorithm>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#include <EnumBitMap.hpp>

#include "registry/config/ConfigTable.hpp"
#include "registry/TupleSchema.hpp"
#include "registry/serializer/CommandPath.hpp"
#include "registry/serializer/ConfigWriter.hpp"
#include "registry/serializer/ValueFormat.hpp"
#include "registry/config/policy/PolicyHelpers.hpp"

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

/// @brief The std::optional<T> a tuple member actually is, bare or seen
/// through IGNOR() (OspfNeighbor::cost and friends) -- same local-copy
/// reasoning as IsOptional above, mirroring TupleStaging.hpp's write-side
/// OptionalInside.
template <typename T>
struct OptionalInside { using type = void; };
template <typename T>
struct OptionalInside<std::optional<T>> { using type = std::optional<T>; };
template <typename T>
requires config::IsIgnoreCompare<T> && IsOptional<typename T::type>::value
struct OptionalInside<T> { using type = typename T::type; };
template <typename T>
using OptionalInsideT = typename OptionalInside<T>::type;
template <typename T>
concept IgnoredOptional = !std::is_void_v<OptionalInsideT<T>>;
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
 * @ingroup CONFIG_SERIALIZER
 *
 * Stateless apart from the index and writer it was constructed with, so one
 * instance can serialize as many registry trees as asked -- the global
 * registry, then each VRF's, with nothing to reset between them.
 *
 * The inverse of the CLI executor: where @ref cli::execution::Executor turns a
 * parsed line into a config write, this turns the config back into lines that
 * would produce it. It drives off the same generic field-visitation machinery
 * the grammar generator and the executor already use -- @c ConfigRegistry::visit,
 * @ref config::visitField, @c ConfigTable.hpp's registry list -- so it needs
 * no per-protocol code: adding a registry to CONFIG_ID_LIST is enough for its
 * fields to serialize.
 *
 * ## What gets printed
 * Only fields whose accessor reports @c overridden() (state @c CANNED or
 * @c UNSET -- anything but @c INHERIT): a field that still defers to its
 * parent scope is exactly what running-config omits on a real router, and
 * printing every field's default would make the output useless as a diff or
 * a record of intent. @c UNSET is included deliberately -- it is what a
 * field explicitly reset with `no`/`default` reaches when it does not
 * support inheritance (@ref config::FieldState), and that reset is itself
 * config a session applied, not silence. A field's canonical spelling comes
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
 *   child's own fields indented underneath, unqualified -- @ref emitOwnedListEntryNested.
 * - A registry reached only by a mid-command rescope, with no mode of its own
 *   (OSPF's `area <N>`: every `range`/`stub`/... command is one full line
 *   typed at the `router ospf` prompt, restating the area number -- there is
 *   no separate `(config-router-area)#`) prints flat instead: each of the
 *   child's own lines restates the owning field's words and the key, with no
 *   indentation and no shared header line, because that is what the grammar
 *   requires to reparse it -- an indented `area stub` with no leading `area 1`
 *   is not a command this grammar accepts -- @ref emitOwnedListEntryFlat.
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
class ConfigSerializer
{
public:
    ConfigSerializer(const CommandPathIndex& index, ConfigWriter& writer)
        : index(index), writer(writer)
    {}

private:
    /// @brief One member/field already appended to a line, and how many words of that
    /// line existed once it was added -- see emitChainedScalar's and appendWords's docs.
    struct ChainAnchor
    {
        cli::tree::Command node;
        size_t pathLen;
    };

    /**
     * @brief Saves linePrefix/linePrefixShared on construction, restores them on
     * destruction -- the save/restore every recursive header (a container's, an
     * owned-list entry's) needs around its own child @ref serialize call, regardless
     * of which of the two shapes (nested sub-mode vs. flat, key-restating) it takes.
     */
    class PrefixScope
    {
    public:
        explicit PrefixScope(ConfigSerializer& s)
            : self(s), savedPrefix(std::move(s.linePrefix)), savedShared(s.linePrefixShared)
        {}
        ~PrefixScope()
        {
            self.linePrefix = std::move(savedPrefix);
            self.linePrefixShared = savedShared;
        }
        PrefixScope(const PrefixScope&) = delete;
        PrefixScope& operator=(const PrefixScope&) = delete;
    private:
        ConfigSerializer& self;
        std::vector<std::string> savedPrefix;
        size_t savedShared;
    };

public:
    /**
     * @brief Serializes every overridden field of @p reg, recursing into child scopes.
     *
     * @tparam ENUM Field enum of @p reg's registry type; drives which
     *              CONFIG_ID_LIST entry supplies configId's registry half.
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

        flushChainedScalar();
    }

private:
    template <typename ENUM, typename Accessor>
    void serializeField(uint16_t regId, uint32_t fieldIdx, Accessor&& accessor)
    {
        using Visited = std::remove_cvref_t<Accessor>;
        const uint32_t configId = cli::tree::CommandNode::packConfig(regId, fieldIdx);

        if constexpr (config::IsRefContainer<Visited>)
        {
            recurseContainer(accessor);
        }
        else if constexpr (config::IsOptionalRefContainer<Visited>)
        {
            recurseOptionalContainer<ENUM>(configId, accessor);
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

    /**
     * @brief The field enum of the registry a container/owned-list @p T wraps.
     *
     * `T::type` (a RegistryContainer/OwnedListField's own `type` alias) is the
     * registry *struct* it wraps (e.g. NdpBaseRegistry), not that struct's field
     * enum -- one more `::type` reaches the enum, inherited from ConfigRegistry
     * itself. Skipping that second unwrap makes isRegisteredV/registryIdV resolve
     * against the struct, which is never in CONFIG_ID_LIST, so a caller doing this
     * unwrap by hand silently no-oped for every REGISTRY_CONTAINER field until the
     * second `::type` was added -- e.g. an interface's inherited NDP base settings
     * never appeared in `show running-config` at all.
     */
    template <typename T>
    using ChildEnumOf = typename T::type::type;

    /// @brief A container field's registry is entered unconditionally; its fields gate themselves.
    template <typename Accessor>
    void recurseContainer(Accessor& accessor)
    {
        using Registry = std::remove_cvref_t<decltype(accessor)>;
        using ChildEnum = ChildEnumOf<Registry>;
        if constexpr (config::isRegisteredV<ChildEnum>)
            serialize<ChildEnum>(accessor.get());
    }

    /**
     * @brief Recurses into an optional container's registry once it has actually been allocated.
     *
     * Same nested-vs-flat choice as @ref serializeOwnedList, minus the key: an
     * OPTIONAL_REGISTRY_CONTAINER is a single slot, not a map, but it still
     * names its own keyword (e.g. "ipv4" for BgpAfVrf::IPV4_UNICAST) that has
     * to appear in the output -- unlike a plain RefContainer, which folds its
     * child's fields straight into the parent's own path with no keyword of
     * its own to restate.
     *
     * See @ref ChildEnumOf's doc for why the double `::type` unwrap matters.
     */
    template <typename ENUM, typename Accessor>
    void recurseOptionalContainer(uint32_t configId, Accessor& accessor)
    {
        using Registry = std::remove_cvref_t<decltype(accessor)>;
        using ChildEnum = ChildEnumOf<Registry>;

        if constexpr (config::isRegisteredV<ChildEnum>)
        {
            if (!accessor.hasValue()) return;

            CommandWords words = index.lookup(configId, gatheredKeys);
            if (words.words.empty()) return;

            const bool nested = index.hasOwnMode(config::registryIdV<ChildEnum>);

            // words.deferredClause is a deferred ancestor's own trailing
            // clause ("vrf WORDVAL") found while climbing to this container's
            // own header -- see CommandWords::deferredClause's doc. This
            // container names no key of its own to place it after (unlike
            // serializeOwnedList's entries), so it belongs right at the end
            // of the header line itself.
            std::vector<std::string> header(words.words.begin(), words.words.end());
            for (std::string_view w : words.deferredClause)
                header.push_back(std::string(w));

            if (nested)
            {
                PrefixScope scope(*this);
                linePrefix.clear();
                linePrefixShared = 0;

                emitLine(header);
                {
                    ConfigWriter::Scope s = writer.scope();
                    serialize<ChildEnum>(accessor.get());
                }
            }
            else
            {
                PrefixScope scope(*this);
                linePrefix = std::move(header);
                linePrefixShared = words.words.size();
                serialize<ChildEnum>(accessor.get());
            }
        }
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

        if constexpr (requires { accessor.hasValue(); })
        {
            if (!accessor.hasValue())
            {
                CommandWords words = resolveWords(configId, accessor);
                if (words.words.empty()) return;

                std::vector<std::string> line(words.words.begin(), words.words.end());
                line.insert(line.begin(), "no");
                emitLine(std::move(line));
                return;
            }
        }

        using Value = std::remove_cvref_t<decltype(accessor.load())>;

        if constexpr (types::isEnumBitMapV<Value>)
        {
            serializeBitMap(configId, accessor.load());
        }
        else if constexpr (isStdTupleV<Value> || config::hasTupleSchemaV<Value>)
        {
            std::vector<std::string> line;
            writeTupleLine(accessor.commandIndex(), accessor.load(), line);
            if (!line.empty()) emitLine(std::move(line));
        }
        else if constexpr (!std::is_same_v<Value, bool> && !SerializableScalar<Value>)
        {
            // TODO
        }
        else if constexpr (std::is_enum_v<Value> && registry::hasEnumSchemaV<Value>)
        {
            // The recorded node, when there is one, already names this exact
            // member -- an enum-change node binds one member each -- so it is
            // as precise as lookupEnumMember and preferred the same way a
            // plain value's node is.
            CommandWords words = resolveWords(configId, accessor,
                [&] { return index.lookupEnumMember(configId, static_cast<uint16_t>(accessor.load()),
                                                     gatheredKeys); });
            if (words.words.empty()) return;

            // An enum member's keyword already names its value, the same way
            // a bare bool does -- no separate value token to append. Chains
            // onto an open line the same as any other scalar (IPsec's
            // `esp aes-cbc 128 <key> md5 <key>` alternates enum and value
            // fields on one line; emitLine here would flush and restart a
            // fresh line at every enum field instead of extending it).
            emitChainedScalar(words, "");
        }
        else
        {
            CommandWords words = resolveWords(configId, accessor);
            if (words.words.empty()) return;

            if constexpr (std::is_same_v<Value, bool>)
            {
                if (accessor.load())
                {
                    // A true bool is a bare keyword -- "dampened" -- with no
                    // value of its own, but it chains onto a sibling field's
                    // open line the same way a value does (maximum-prefix's
                    // dampened alongside its own <N> and reset-time <M>).
                    emitChainedScalar(words, "");
                }
                else
                {
                    // A negated bool's `no <path>` is its own full command,
                    // never a trailing clause of a sibling field's line.
                    std::vector<std::string> line(words.words.begin(), words.words.end());
                    line.insert(line.begin(), "no");
                    emitLine(std::move(line));
                }
            }
            else
            {
                emitChainedScalar(words, formatScalarValue(words, accessor.load()));
            }
        }
    }

    /**
     * @brief Formats a scalar field's value, mirroring translateValue's pattern-driven parse.
     *
     * Most types parse themselves regardless of pattern -- ExecutorUtils.hpp's
     * translateValue dispatches a types::Mac or types::IPv4Address field to
     * its own extractor no matter which placeholder wrote it, and formatValue
     * already mirrors that side correctly by dispatching on T alone. Pattern
     * only matters on the parse side for a field stored as a bare unsigned
     * integer, where the same width otherwise carries no hint of what the
     * number actually means: translateValue's P_IPV4 case reads a uint32_t as
     * a packed address and a uint8_t as a mask length (extractMaskLength),
     * two different reinterpretations of the same pattern depending on width.
     * This mirrors exactly those two cases -- nothing else needs one, since
     * every other pattern either has no shape of its own (P_NUMRNG is still
     * just a number) or already parses via a type match formatValue already
     * covers. @p words.node is the node @ref resolveWords found actually
     * wrote the value, when that provenance is known; with no such node
     * (never written by a session) there is nothing to prefer over the type.
     */
    template <typename T>
    std::string formatScalarValue(const CommandWords& words, T value)
    {
        return formatPatternedValue(words.node ? words.node.name() : std::string_view{}, value);
    }

    /**
     * @brief The name-keyed core of @ref formatScalarValue, also used by a
     * tuple member's own value (@ref formatOneValue) -- the same P_IPV4
     * reinterpretation applies regardless of whether the matched node is a
     * plain field's own path or a tuple member's node in the middle of
     * @ref writeTupleLine's climb (OSPF's `network ... area <0-...>` vs.
     * `area A.B.C.D`, both binding OspfNetwork::area).
     */
    template <typename T>
    std::string formatPatternedValue(std::string_view nodeName, T value)
    {
        if constexpr (std::is_same_v<T, uint32_t> || std::is_same_v<T, uint8_t>)
        {
            if (!nodeName.empty() && cli::matchVolatilePattern(nodeName) == cli::P_IPV4)
            {
                if constexpr (std::is_same_v<T, uint32_t>)
                    return formatValue(types::IPv4Address(value));
                else
                {
                    const uint32_t mask = value == 0 ? 0u
                                         : value >= 32 ? 0xFFFFFFFFu
                                         : 0xFFFFFFFFu << (32 - value);
                    return formatValue(types::IPv4Address(mask));
                }
            }
        }
        return formatValue(value);
    }

    /**
     * @brief Resolves a scalar field's canonical path, preferring the node that actually wrote it.
     *
     * @ref CommandPathIndex::lookup and friends always answer from the
     * index's one-time build-order tie-break, which several sibling nodes
     * binding the same field (a plain-numeric and a dotted-decimal route tag,
     * a value form and a `no` form) makes an arbitrary choice among equally
     * valid spellings. A field remembers which node's `set()` actually wrote
     * its live value (@c commandIndex) -- when present, that is the accurate
     * answer, so it is tried first via @ref CommandPathIndex::lookupByNode;
     * @p fallback (or @ref CommandPathIndex::lookup by default) covers a
     * field with no recorded writer, e.g. one still at a `no`/default state
     * that is nonetheless UNSET rather than INHERIT.
     */
    template <typename Accessor>
    CommandWords resolveWords(uint32_t configId, const Accessor& accessor)
    {
        return resolveWords(configId, accessor, [&] { return index.lookup(configId, gatheredKeys); });
    }

    template <typename Accessor, typename Fallback>
    CommandWords resolveWords(uint32_t configId, const Accessor& accessor, Fallback&& fallback)
    {
        if constexpr (requires { accessor.commandIndex(); })
        {
            CommandWords words = index.lookupByNode(accessor.commandIndex(), gatheredKeys);
            if (!words.words.empty()) return words;
        }
        return fallback();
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

            CommandWords words = index.lookupEnumMember(configId, static_cast<uint16_t>(i), gatheredKeys);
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
            // One commandIndex per field (see ConfigTypes.hpp), not per
            // entry -- every entry in this list prints through whichever
            // node last wrote any of them, the same pre-existing coarseness
            // as any other field the executor did not touch this write.
            const uint32_t written = accessor.commandIndex();
            accessor.readEach([&](const auto& element)
            {
                std::vector<std::string> line;
                writeTupleLine(written, element, line);
                if (!line.empty()) emitLine(std::move(line));
            });
        }
        else if constexpr (SerializableScalar<Element>)
        {
            CommandWords words = index.lookup(configId, gatheredKeys);
            if (words.words.empty()) return;

            accessor.readEach([&](const auto& element)
            {
                std::vector<std::string> line(words.words.begin(), words.words.end());
                line.push_back(formatValue(element));
                emitLine(std::move(line));
            });
        }
    }

    /**
     * @brief Formats member @p member of @p tup, or nothing if it carries no
     * value to print (an unset optional, a false bool, a zero InterfaceKey).
     *
     * A bare bool is a keyword named by being true, so it prints as "" (its
     * own node's name is the whole of it, no separate value token) rather
     * than being skipped outright the way false is -- @ref writeTupleLine
     * tells the two apart via the returned optional itself vs. an empty
     * string inside it.
     *
     * @p nodeName is the tuple-member node's own matched name (the "<0-...>"
     * or "A.B.C.D" the line actually took) -- passed through to
     * @ref formatOneValue for the same pattern-driven reprint
     * @ref formatScalarValue already does for a plain (non-tuple) field, so a
     * uint32_t member bound through a P_IPV4 node (OSPF's `network ... area
     * <N>` vs. `area A.B.C.D`, both OspfNetwork::area) prints dotted-decimal
     * rather than the packed integer regardless of which sibling wrote it.
     *
     * @p bitIndex is the calling node's own tupleEnumIndex() when it names
     * one flag of a bitmap member (BgpLocalAs::props' "no-prepend", say),
     * REGISTRY_EXT_NONE otherwise. A bitmap member has no single value the
     * way a plain enum member's whole field does -- several flags can be set
     * at once, each from a different ancestor node in writeTupleLine's climb
     * -- so unlike the plain-enum branch below (named by being typed at all,
     * the whole member is that one keyword) this answers only for the one
     * flag @p bitIndex names, the same "named means true" bare-keyword
     * convention a bool member already has.
     */
    template <typename Tuple>
    std::optional<std::string> formatTupleMemberValue(const Tuple& tup, uint16_t member,
                                                       std::string_view nodeName,
                                                       uint16_t bitIndex = cli::tree::CommandNode::REGISTRY_EXT_NONE)
    {
        std::optional<std::string> out;
        [&]<std::size_t... Is>(std::index_sequence<Is...>)
        {
            ([&]{
                if (member != Is) return;
                const auto& elem = std::get<Is>(tup);
                using Elem = std::remove_cvref_t<decltype(elem)>;

                if constexpr (std::is_same_v<Elem, bool>)
                {
                    if (elem) out = "";
                }
                else if constexpr (config::IgnoredBool<Elem>)
                {
                    if (elem.value) out = "";
                }
                else if constexpr (rt::IsOptional<Elem>::value)
                {
                    if (elem.has_value()) out = formatOneValue(*elem, nodeName);
                }
                else if constexpr (rt::IgnoredOptional<Elem>)
                {
                    // IGNOR(optional) (OspfNeighbor::cost and friends): same
                    // unwrap as IgnoredBool above, one level deeper.
                    if (elem.value.has_value()) out = formatOneValue(*elem.value, nodeName);
                }
                else if constexpr (types::isEnumBitMapV<Elem>)
                {
                    if (bitIndex != cli::tree::CommandNode::REGISTRY_EXT_NONE
                        && elem.test(static_cast<typename Elem::Enum>(bitIndex)))
                        out = "";
                }
                else if constexpr (std::is_enum_v<Elem> && registry::hasEnumSchemaV<Elem>)
                {
                    out = "";
                }
                else
                {
                    out = formatOneValue(elem, nodeName);
                }
            }(), ...);
        }(std::make_index_sequence<std::tuple_size_v<config::TupleBaseOf<Tuple>>>{});
        return out;
    }

    template <typename T>
    std::optional<std::string> formatOneValue(const T& value, std::string_view nodeName = {})
    {
        if constexpr (SerializableScalar<T>)
        {
            return formatPatternedValue(nodeName, value);
        }
        else return std::nullopt;
    }

    /**
     * @brief Builds one tuple's line by walking backward from the single node
     * that wrote it, splicing in each member's value where its own node sits.
     *
     * commandIndex records one node per field (see ConfigTypes.hpp) -- for a
     * tuple that is the deepest node reached on the line that actually wrote
     * it (see TupleStaging.hpp's deepestMember), e.g. `in` for `distribute-
     * list 1 in`. Rather than resolving each member's canonical path
     * independently and reassembling their order afterward, this walks that
     * one node up to the mode root exactly once -- the same walk @ref
     * CommandPathIndex::buildWords does -- and at every ancestor that is
     * itself a tuple-member node (@ref cli::tree::CommandNode::hasTuple()),
     * asks @ref formatTupleMemberValue for that member's value instead of
     * printing the ancestor's own name. `in` itself is such a node too (its
     * own enum member, named by being typed) but names no separate value,
     * so it still just contributes its own word; `<1-199>` (filterList)
     * contributes "1" instead of a placeholder name it was never going to
     * have anyway (see buildWords's placeholder skip). A plain keyword
     * ancestor (`distribute-list`) contributes its own name exactly as
     * buildWords already does for a non-tuple field.
     *
     * The walk needs no cross-member sort and no per-member CommandPathIndex
     * lookup: every ancestor visited is, by construction, on the one real
     * path the line actually took, in the one order it was actually typed.
     */
    template <typename Tuple>
    void writeTupleLine(uint32_t configIndex, const Tuple& tup, std::vector<std::string>& line)
    {
        if (configIndex == config::NO_COMMAND_INDEX) return;

        cli::tree::Command node = index.nodeAt(configIndex);
        if (!node) return;

        std::vector<std::string> reversed;
        uint16_t lastTupleMember = cli::tree::CommandNode::REGISTRY_EXT_NONE;
        uint16_t lastTupleEnumIdx = cli::tree::CommandNode::REGISTRY_EXT_NONE;
        for (cli::tree::Command c = node; c; c = c.parent())
        {
            if (c.node().hasTuple())
            {
                const uint16_t member = c.node().tupleMember();
                // A two-token value (see the doc above) reaches this member
                // from two tree levels with no enum index of its own, so the
                // plain member check is enough to catch the repeat. A bitmap
                // member (BgpLocalAs::props' "no-prepend"/"replace-as"/
                // "dual-as") reaches the SAME member from as many ancestors
                // as bits are set, each with its own tupleEnumIndex() and its
                // own word to print -- collapsing those the same way would
                // drop every bit but the deepest.
                const bool isEnumMember = c.node().hasTupleEnum();
                const uint16_t enumIdx = isEnumMember ? c.node().tupleEnumIndex()
                                                       : cli::tree::CommandNode::REGISTRY_EXT_NONE;
                if (member == lastTupleMember && (!isEnumMember || enumIdx == lastTupleEnumIdx))
                    continue;

                if (std::optional<std::string> value = formatTupleMemberValue(tup, member, c.name(), enumIdx))
                {
                    lastTupleMember = member;
                    lastTupleEnumIdx = enumIdx;
                    if (value->empty()) { /* fall through */ }
                    else { reversed.push_back(*value); continue; }
                }
                else
                {
                    continue; // Member carries nothing to show; skip this ancestor entirely.
                }
            }

            std::string_view name = c.name();
            if (name.empty() || name == "<cr>") continue;
            if (cli::matchVolatilePattern(name) != cli::P_NONE) continue;
            if (interface::getInterfaceType(name) != interface::InterfaceType::UNDEFINED) continue;
            reversed.push_back(std::string(name));
        }

        line.insert(line.end(), reversed.rbegin(), reversed.rend());
    }

    /**
     * @brief Appends the words a member's path adds beyond whichever earlier member it
     * chains onto, or the whole path if it opens a fresh run of its own.
     *
     * Mirrors @ref emitChainedScalar's anchor walk exactly, at tuple-member
     * granularity instead of field granularity -- see its doc for the two
     * tree shapes this distinguishes. No subsumed-member check is needed
     * here the way emitChainedScalar needs one for sibling fields: a tuple's
     * members are visited in declared order, never revisiting an earlier,
     * shallower one after a deeper descendant already printed.
     */
    static void appendWords(const CommandWords& words, std::vector<std::string>& line,
                            std::vector<ChainAnchor>& anchors)
    {
        if (words.words.empty()) return;

        if (words.node)
        {
            for (cli::tree::Command c = words.node.parent(); c; c = c.parent())
            {
                auto it = std::find_if(anchors.begin(), anchors.end(),
                    [&](const ChainAnchor& a) { return a.node.nodeIndex() == c.nodeIndex(); });
                if (it == anchors.end()) continue;

                line.insert(line.end(),
                    words.words.begin() + static_cast<ptrdiff_t>(it->pathLen), words.words.end());
                anchors.push_back({words.node, words.words.size()});
                return;
            }
        }

        const size_t skip = std::mismatch(line.begin(), line.end(), words.words.begin(),
            words.words.begin() + static_cast<ptrdiff_t>(std::min(line.size(), words.words.size())))
            .second - words.words.begin();
        line.insert(line.end(), words.words.begin() + static_cast<ptrdiff_t>(skip), words.words.end());
        anchors.push_back({words.node, words.words.size()});
    }

    /**
     * @brief Recurses into every child of an owned-list field (areas, neighbors, VRFs, ...).
     *
     * Two shapes, chosen by @ref CommandPathIndex::hasOwnMode -- see the file
     * doc's "Owned-list fields" section for why they have to differ, and
     * @ref emitOwnedListEntryNested / @ref emitOwnedListEntryFlat for each shape's
     * own printing. This method itself only builds what both shapes need for one
     * entry: the key's own words and the deferred-resolver bookkeeping around it.
     */
    template <typename ENUM, typename Accessor>
    void serializeOwnedList(uint32_t configId, Accessor& accessor)
    {
        using Field = typename Accessor::Field;
        using ChildEnum = ChildEnumOf<Field>;

        if constexpr (!config::isRegisteredV<ChildEnum>) return;

        CommandWords words = index.lookup(configId, gatheredKeys);
        if (words.words.empty()) return;

        const bool nested = index.hasOwnMode(config::registryIdV<ChildEnum>);
        const bool deferredContainer = words.node.valid() && words.node.node().hasDeferred();

        for (auto& [key, child] : accessor.get())
        {
            const CommandWords keyWords = index.lookupByNode(child->keyCommandIndex, gatheredKeys);
            const std::string keyWord = keyToString(key, keyWords);

            std::vector<std::string_view> resolverWords;
            if (deferredContainer && !keyWord.empty())
            {
                resolverWords = index.resolverWords(child->keyCommandIndex);
                resolverWords.push_back(keyWord);
            }

            std::vector<std::string> prefix(words.words.begin(), words.words.end());
            if (deferredContainer)
                prefix.insert(prefix.end(), resolverWords.begin(), resolverWords.end());
            else if (!keyWord.empty())
                prefix.push_back(keyWord);
            for (std::string_view w : keyWords.deferredClause)
                prefix.push_back(std::string(w));

            if (deferredContainer && !keyWord.empty())
                gatheredKeys.push_back({words.node.node().deferKey(), resolverWords});

            if (nested)
                emitOwnedListEntryNested<ChildEnum>(prefix, *child);
            else
                emitOwnedListEntryFlat<ChildEnum>(prefix, words.words.size(), *child);

            if (deferredContainer && !keyWord.empty())
                gatheredKeys.pop_back();
        }
    }

    /**
     * @brief The sub-mode shape of one owned-list entry: a header line for @p prefix,
     * then @p child's own fields indented underneath, unqualified.
     */
    template <typename ChildEnum, typename ChildRegistry>
    void emitOwnedListEntryNested(const std::vector<std::string>& prefix, ChildRegistry& child)
    {
        PrefixScope scope(*this);
        linePrefix.clear();
        linePrefixShared = 0;

        emitLine(prefix);
        {
            ConfigWriter::Scope s = writer.scope();
            serialize<ChildEnum>(child);
        }
    }

    /**
     * @brief The flat shape of one owned-list entry: no header, no indentation --
     * @p child's own lines each pick up @p prefix via @ref emitLineDirect's
     * linePrefix splice instead (see its doc), so the printed line restates
     * @p prefix in place of the rescoped field path @p child's own lines resolve to.
     *
     * @p keySharedLen is @p prefix's own length -- linePrefixShared, so a child
     * line's leading words (its own restatement of this field's path) are dropped
     * before @p prefix is spliced in, same as linePrefix's other user.
     *
     * A key node marked `hasCarriageReturn()` accepts a bare `area 1` with no
     * trailing clause, so a child with nothing else overridden would otherwise
     * disappear from output entirely (no field prints, hence no line ever picks
     * up @p prefix) even though the key itself is real config a session typed --
     * @p keyStandsAlone is the flat shape's own detection since the nested
     * shape's unconditional header line has no such gap to cover.
     */
    template <typename ChildEnum, typename ChildRegistry>
    void emitOwnedListEntryFlat(const std::vector<std::string>& prefix, size_t keySharedLen,
                                ChildRegistry& child)
    {
        PrefixScope scope(*this);
        linePrefix = prefix;
        linePrefixShared = keySharedLen;
        const bool keyStandsAlone = child.keyCommandIndex != config::NO_COMMAND_INDEX
            && index.nodeAt(child.keyCommandIndex).hasCarriageReturn();
        const size_t before = writer.str().size();
        serialize<ChildEnum>(child);
        if (keyStandsAlone && writer.str().size() == before)
            writer.line(prefix);
    }

    /**
     * @brief Formats an owned-list key, preferring whichever grammar form
     * actually wrote it over the type's plain default (see keyCommandIndex's
     * doc on ConfigRegistry) -- the same pattern-driven reprint
     * @ref formatScalarValue already does for an ordinary field.
     */
    template <typename K>
    std::string keyToString(const K& k, const CommandWords& keyWords)
    {
        return formatScalarValue(keyWords, k);
    }

    /**
     * @brief Applies the flat-owned-list prefix, when one is set, and writes.
     *
     * A flat (non-nested) owned-list child's lines all pick up the enclosing
     * field-plus-key words without each producer needing to know it is
     * inside one. Nested sub-mode printing never sets linePrefix, so this is
     * a no-op there -- the existing indentation carries the context instead.
     *
     * A child field's own path already restates the owned-list field's own
     * words ("area", not the key -- see serializeOwnedList), since it is
     * resolved from the very same rescoped grammar node. linePrefixShared is
     * how many of @p line's leading words are exactly that restatement, so
     * they are dropped before linePrefix (the full "area 1") is spliced in,
     * the same shared-prefix trick @ref appendWords uses for tuple members.
     *
     * Bypasses the chained-scalar buffer below -- only @ref emitLine and
     * @ref flushChainedScalar call this, never a field producer directly.
     *
     * @warning Not enforced by anything but this convention: a new field
     * producer calling this instead of @ref emitLine would silently skip
     * flushing whatever chained-scalar line was still pending.
     */
    void emitLineDirect(std::vector<std::string> line)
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

    /**
     * @brief Closes any pending chained-scalar line, then writes @p line.
     *
     * Every producer in this class (scalar, bitmap, tuple, list, a
     * container's own header) funnels its finished line through here instead
     * of calling emitLineDirect or writer.line() directly, so none of them
     * need to know about the chained-scalar special case below -- printing
     * any of these always closes a chain that was still open.
     */
    void emitLine(std::vector<std::string> line)
    {
        flushChainedScalar();
        emitLineDirect(std::move(line));
    }

    /**
     * @brief Writes a plain scalar field's contribution, chaining onto the previous one
     * when the grammar models several independent fields as trailing clauses of one command.
     *
     * Several independent ATOMIC_FIELDs can share one command line without
     * being a tuple -- `fall-over [bfd [single-hop|multi-hop] [check-control-
     * plane-failure]]` is four separate bools, `maximum-prefix <N> [dampened]
     * [reset-time <M>]` four separate fields mixing a value and bools. Each
     * later field's own CommandPathIndex path restates some earlier field's
     * path as a genuine prefix, but *which* earlier field varies: `single-hop`
     * (a child of `bfd`) restates `fall-over`'s path, while a `check-control-
     * plane-failure` reached through `single-hop` restates *that* deeper
     * path instead. So every field actually merged into the open line is kept
     * as a candidate anchor (@c chainAnchors), not just the most recent one:
     * a later field's own node is walked up (@ref cli::tree::Command::parent)
     * looking for ANY of them, and whichever is found tells how many of the
     * new field's words are already covered -- the same shared-prefix
     * relationship @ref appendWords resolves for tuple members, generalized
     * across sibling fields instead of within one tuple.
     *
     * @p value is the formatted value token, or empty for a bare keyword
     * field (a bool has none of its own).
     *
     * Any field printed in between that does NOT go through this -- a tuple,
     * bitmap, a container's own header -- goes through @ref emitLine instead,
     * which always closes the chain first, so a chain here only ever extends
     * a line that is still the most recent thing printed.
     */
    void emitChainedScalar(const CommandWords& words, std::string value)
    {
        if (words.node && !chainAnchors.empty())
        {
            // A field whose own node is itself an ancestor of something
            // already merged (SINGLE_HOP's node is CHECK_CONTROL_PLANE_
            // FAILURE's parent, once the line went through it first) has
            // nothing left to contribute: every word its own path would add
            // is already in pendingLine from the deeper field's merge, and
            // a bare bool carries no value of its own to lose by skipping it.
            for (const ChainAnchor& a : chainAnchors)
                for (cli::tree::Command c = a.node; c; c = c.parent())
                    if (c.nodeIndex() == words.node.nodeIndex())
                        return;

            for (cli::tree::Command c = words.node.parent(); c; c = c.parent())
            {
                auto it = std::find_if(chainAnchors.begin(), chainAnchors.end(),
                    [&](const ChainAnchor& a) { return a.node.nodeIndex() == c.nodeIndex(); });
                if (it == chainAnchors.end()) continue;

                pendingLine.insert(pendingLine.end(),
                    words.words.begin() + static_cast<ptrdiff_t>(it->pathLen), words.words.end());
                insertDeferredValue(pendingLine, words, value, pendingLine.size() - words.words.size() + it->pathLen);
                chainAnchors.push_back({words.node, words.words.size()});
                return;
            }
        }

        // Starts a fresh chain: this field's own node becomes the one anchor
        // every later field in the same run is compared against.
        flushChainedScalar();
        pendingLine.assign(words.words.begin(), words.words.end());
        insertDeferredValue(pendingLine, words, value, 0);
        chainAnchors.push_back({words.node, words.words.size()});
    }

    /**
     * @brief Appends @p value at the end of @p line, or splices it in at
     * @c words.deferredValueAt (offset by @p base, where @p words's own
     * words begin within @p line) when a deferred ancestor placed it
     * somewhere earlier -- see CommandWords::deferredValueAt's doc.
     */
    static void insertDeferredValue(std::vector<std::string>& line, const CommandWords& words,
                                    const std::string& value, size_t base)
    {
        if (value.empty()) return;
        const size_t at = std::min(base + words.deferredValueAt, line.size());
        line.insert(line.begin() + static_cast<ptrdiff_t>(at), value);
    }

    /// @brief Writes a held-back chained-scalar line, if any -- the chain closes.
    void flushChainedScalar()
    {
        if (!pendingLine.empty())
        {
            emitLineDirect(std::move(pendingLine));
            pendingLine.clear();
        }
        chainAnchors.clear();
    }

    const CommandPathIndex& index;
    ConfigWriter& writer;
    std::vector<std::string> linePrefix;
    size_t linePrefixShared = 0;
    std::vector<std::string> pendingLine;
    std::vector<ChainAnchor> chainAnchors;

    /**
     * @brief Every deferred key resolved so far on the way down from the mode
     * root to whichever owned-list entry is currently being printed.
     *
     * Grows on entry to a deferred owned list's own iteration and shrinks back
     * on the way out, mirroring linePrefix's save/restore discipline -- a
     * child several levels deeper than where a key was gathered still needs
     * it (BGP's `address-family` gathers "vrf WORDVAL" for every field printed
     * anywhere under that VRF's own address-family entry, arbitrarily deep).
     * Looked up by deferKey rather than position, since a resolver's value
     * belongs wherever CommandPathIndex::buildWords finds a deferred ancestor
     * with a matching key while it climbs, not at any fixed offset.
     */
    std::vector<GatheredKey> gatheredKeys;
};
}

// Declares serialize<ENUM, Registry> as defined elsewhere, one registry at a
// time, for every entry in CONFIG_ID_LIST -- see ConfigSerializerExtern.hpp's
// doc. Included here, after the class itself, so it also covers every
// recursive serialize<ChildEnum> call inside this file, not just calls from
// outside it.
#include "registry/serializer/ConfigSerializerExtern.hpp"

#endif // CONFIG_SERIALIZER_CONFIG_SERIALIZER_HPP
