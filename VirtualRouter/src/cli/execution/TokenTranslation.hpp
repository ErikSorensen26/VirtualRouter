/**
 * @file TokenTranslation.hpp
 * @brief Turning CLI tokens into typed config values, for the executor and the action registry.
 */

#ifndef TOKEN_TRANSLATION_HPP
#define TOKEN_TRANSLATION_HPP

#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

#include <IPAddress.h>

#include "cli/session/CliUtils.h"
#include "cli/session/Token.hpp"
#include "cli/modes/Context.hpp"
#include "registry/config/ConfigTypes.hpp"
#include "registry/TupleSchema.hpp"

namespace cli::execution::utils
{

/// @brief True when T is a tuple-schema type or a bare std::tuple (see the specialization below).
template <typename T>
struct IsTuple : std::bool_constant<config::hasTupleSchemaV<T>> {};

/**
 * @brief True when a field's value can be written from a single token.
 *
 * Kind is necessary but not sufficient. The accessor's set() compares old
 * against new to decide whether to fire the live-notification applier, so a
 * value type without operator!= cannot be written at all -- several struct
 * valued fields are in that position. Testing the type here keeps those fields
 * out rather than breaking the build for the whole registry.
 *
 * A tuple-schema value (BgpLocalAs and friends) is excluded even though
 * std::tuple's own operator!= satisfies the requires-clause below: it has no
 * single-token spelling of its own (translateValue has no case for it, and
 * never should -- TupleStaging.hpp is what fills one, member by member,
 * across however many tokens the line actually has). Writing it here would
 * mean genuinely translating a whole tuple from one token, which cannot
 * succeed, rather than the field simply having nothing for this bare/gating
 * node to do -- the same "keyword that only routed the parse" case
 * execute()'s own fallthrough already treats as fine, not a failure.
 */
template <typename Field>
concept TokenWritable =
    (config::IsAtomicField<Field>
  || config::IsOptionalAtomicField<Field>
  || config::IsValueField<Field>)
    && !IsTuple<typename Field::type>::value
    && requires (typename Field::type a) { { a != a } -> std::convertible_to<bool>; };

template <typename... Ts>
struct IsTuple<std::tuple<Ts...>> : std::true_type {};

/**
 * @brief True when a list field's entries are plain values rather than tuples.
 *
 * A tuple entry is assembled from members named across the line and cannot be
 * written until it is complete, which is what @ref TupleStaging.hpp exists for.
 * A scalar entry has nothing to assemble: the token is the whole entry, so it
 * is appended where it is read, the same as any single-valued field.
 *
 * Equality is required for the same reason @ref TokenWritable requires
 * inequality: setListEntry searches the list before appending, so an entry type
 * that cannot be compared cannot be written. Testing it here keeps those fields
 * out rather than breaking the build for the whole registry.
 */
template <typename Field>
concept ScalarListWritable =
    config::IsListField<Field>
 && !IsTuple<typename Field::element>::value
 && requires (typename Field::element a) { { a == a } -> std::convertible_to<bool>; };

/**
 * @brief True for keys built from two tokens rather than one.
 *
 * Kept as an explicit list, matching translateDoubleValue's own branches, so the
 * two cannot disagree about which types take the double form -- a key that is
 * double there and single here would parse as a failure rather than as the shape
 * mismatch it is.
 */
template <typename K>
concept DoubleKeyed =
    std::is_same_v<K, interface::InterfaceKey>
 || std::is_same_v<K, types::IPPrefix>
 || std::is_same_v<K, types::IPv4Prefix>;

/**
 * @brief True for tuple members that may be built from two tokens.
 *
 * The same set as @ref DoubleKeyed, but seen through IGNOR: a member's wrapper
 * says how the value compares, not how it is spelled on the command line, so a
 * wrapped prefix is still eligible. translateDoubleValue unwraps to match.
 *
 * Eligible, not obliged: which spelling a member arrives in is the grammar's
 * choice, and @ref takeValue reads whichever was staged.
 */
template <typename T>
concept DoubleValued =
    DoubleKeyed<T>
 || (config::IsIgnoreCompare<T> && DoubleKeyed<std::remove_cvref_t<decltype(std::declval<T&>().value)>>);

/**
 * @brief Converts two consecutive tokens into a composite destination type `T`.
 *
 * Used where a single config value requires two tokens on the command line,
 * such as an interface key (type + number) or an address+mask pair.
 *
 * @tparam T      Destination composite type.
 * @param value   Output parameter populated on success.
 * @param token1  First CLI token.
 * @param token2  Second CLI token.
 * @return True if both tokens could be combined into the requested type.
 */
template <typename T>
bool translateDoubleValue(T& value, const Token& token1, const Token& token2)
{
    if constexpr (config::IsIgnoreCompare<T>)
        return translateDoubleValue(value.value, token1, token2);
    else if constexpr (std::is_same_v<T, interface::InterfaceKey>)
        return cli::utils::extractInterfaceId(token1.value, token2.value, value);
    else if constexpr (std::is_same_v<T, types::IPPrefix>)
        return cli::utils::extractIPv4Prefix(token1, token2, value);
    else if constexpr (std::is_same_v<T, types::IPv4Prefix>)
        return cli::utils::extractIPv4Prefix(token1, token2, value);
    return false;
}

/**
 * @brief Converts a single token's string value into the destination type `T`.
 *
 * Dispatch is fully compile-time: each `if constexpr` branch handles a
 * specific type family (bool, float, MAC, IP address types, unsigned integers,
 * enums, and strings). Returns false if the token cannot be interpreted as
 * the requested type.
 *
 * @tparam T     Destination value type; deduced from the `value` argument.
 * @param value  Output parameter populated on success.
 * @param token  Source CLI token (carries both raw string and pattern tag).
 * @return True if translation succeeded, false if the token was invalid for `T`.
 */
template <typename T>
bool translateValue(T& value, const Token& token)
{
    if constexpr (config::IsIgnoreCompare<T>)
        return translateValue(value.value, token);
    else if constexpr (std::is_same_v<T, bool>)
        return true;
    else if constexpr (std::is_floating_point_v<T>)
        return cli::utils::stofloat(value, token.value);
    else if constexpr (std::is_same_v<T, types::Mac>)
        return cli::utils::extractMacAddress(token.value, value);
    else if constexpr (std::is_same_v<T, types::IPAddress>)
        return cli::utils::extractIPAddress(token.value, value);
    else if constexpr (std::is_same_v<T, types::IPv4Address>)
        return cli::utils::extractIPv4Address(token.value, value);
    else if constexpr (std::is_same_v<T, types::IPv6Address>)
        return cli::utils::extractIPv6Address(token.value, value);
    else if constexpr (std::is_same_v<T, types::IPPrefix>)
        return cli::utils::extractIPPrefix(token.value, value);
    else if constexpr (std::is_same_v<T, types::IPv4Prefix>)
        return cli::utils::extractIPv4Prefix(token.value, value);
    else if constexpr (std::is_same_v<T, types::IPv6Prefix>)
        return cli::utils::extractIPv6Prefix(token.value, value);
    else if constexpr (std::is_unsigned_v<T>)
    {
        if constexpr (std::is_same_v<uint32_t, T>)
        {
            if (token.pattern == P_IPV4)
            {
                types::IPv4Address addr;
                if (cli::utils::extractIPv4Address(token.value, addr))
                { value = addr.addr; return true; }
                else return false;
            }
        }

        if constexpr (std::is_same_v<uint8_t, T>)
        {
            if (token.pattern == P_IPV4)
                return cli::utils::extractMaskLength(token.value, value);
        }

        return cli::utils::stouint(value, token.value);
    }
    else if constexpr (std::is_enum_v<T>)
    {
        using Under = std::underlying_type_t<T>;
        Under tmp{};
        if (!cli::utils::stoint(tmp, token.value))
            return false;
        value = static_cast<T>(tmp);
        return true;
    }
    else if constexpr (std::is_same_v<T, std::string>)
    {
        value = token.value;
        return true;
    }
    return false;
}

/**
 * @brief Reads one value of type `T` from the front of @p toks, taking as many tokens as `T` is spelled with.
 *
 * The one place that decides arity, so config writes, owned-list keys, action args and show all agree: a type in
 * @ref DoubleValued takes two tokens (`GigabitEthernet 1`, `A.B.C.D MASK`) and falls back to one when the second
 * word does not complete it or is absent (`A.B.C.D/nn`, which the single-token translation already reads); every
 * other type takes one. It runs after the field is visited, since only then is `T` known.
 *
 * @param value Output parameter populated on success.
 * @param toks  The tokens from the value's first word onward.
 * @return How many tokens were consumed, or 0 when the value could not be read.
 */
template <typename T>
size_t takeValue(T& value, std::span<Token*> toks)
{
    if (toks.empty() || !toks[0]) return 0;

    if constexpr (DoubleValued<T>)
    {
        if (toks.size() > 1 && toks[1] && translateDoubleValue(value, *toks[0], *toks[1]))
            return 2;
    }

    return translateValue(value, *toks[0]) ? 1 : 0;
}

/**
 * @brief Index in a run where a value of type `T` begins, given the index of its last (pattern) word.
 *
 * A two-word value starts at its literal first word, the one before the placeholder (`GigabitEthernet` before
 * `1`), which is never a pattern token and so is not found by scanning for one. Shared by owned-list keys and
 * action args, which both locate a value by its last word.
 *
 * @tparam T       The value's type.
 * @param lastPos  Index of the value's last pattern word in the run.
 * @return Index of the value's first word.
 */
template <typename T>
constexpr size_t valueStart(size_t lastPos)
{
    return (DoubleValued<T> && lastPos > 0) ? lastPos - 1 : lastPos;
}

/**
 * @brief Applies negate or default semantics to a registry field before token translation.
 *
 * If the context's `negate` flag is set, calls `field.unset()`. If `defaulted`
 * is set, calls `field.setDefault()`. Returns true in either case so the caller
 * can skip further token parsing.
 *
 * @tparam T     Field type (AtomicField, OptionalAtomicField, or ValueField).
 * @param field  Registry field to reset.
 * @param ctx    Execution context carrying the negate/default flags.
 * @return True if the field was reset; false if normal token translation should proceed.
 */
template <typename T>
requires config::IsAtomicField<typename T::Field> || config::IsOptionalAtomicField<typename T::Field> || config::IsValueField<typename T::Field>
bool handleValueReset(T field, cli::Context& ctx)
{
    if (ctx.negate)
    {
        field.unset();
        return true;
    }
    else if (ctx.defaulted)
    {
        field.setDefault();
        return true;
    }
    return false;
}

/**
 * @brief Sets a boolean registry field, respecting negate and default context flags.
 *
 * Negation sets the toggle to `false`; `defaulted` calls `setDefault()`;
 * otherwise sets the toggle to `true`.
 *
 * @tparam T      Boolean field type.
 * @param toggle  Field to modify.
 * @param ctx     Execution context.
 * @param cmdIdx  Node that wrote the field, recorded so the value can be traced
 *                back to the command. Defaulting it leaves the field unattributed.
 */
template <typename T>
requires (config::IsAtomicField<typename T::Field> || config::IsOptionalAtomicField<typename T::Field> || config::IsValueField<typename T::Field>)
void setToggleValue(T toggle, cli::Context& ctx,
                    uint32_t cmdIdx = config::NO_COMMAND_INDEX)
{
    static_assert(std::is_same_v<bool, typename T::Field::type>,
                  "Field given must hold a boolean type.");
    if (ctx.negate)
    {
        toggle.set(false, cmdIdx);
        return;
    }
    else if (ctx.defaulted)
    {
        toggle.setDefault();
        return;
    }

    toggle.set(true, cmdIdx);
}

/**
 * @brief The node to record as a value's provenance: the deeper of its words' own nodes.
 *
 * Mirrors TupleStaging.hpp's deepestMember for the same reason: a live field's
 * commandIndex is walked purely upward by CommandPathIndex::buildWords, so it
 * has to be the leaf the line actually reached ("<Ethernet>", the number, not
 * "Ethernet", the keyword above it) or the walk starts mid-tree and misses
 * whatever sits below the recorded node on the real path.
 *
 * @param toks The run the value was read from.
 * @param used How many of its tokens @ref takeValue consumed.
 * @return Node index to store with the value.
 */
inline uint32_t valueNode(std::span<Token*> toks, size_t used)
{
    const Token* first = toks[0];
    if (used < 2) return first->node.nodeIndex();

    const Token* second = toks[1];
    return (second->node.depth() > first->node.depth() ? second : first)->node.nodeIndex();
}

/**
 * @brief Translates the front of a run into a registry field value.
 *
 * Checks negate/default flags first via @ref handleValueReset. If neither is
 * set, reads the value via @ref takeValue and stores it with `field.set()`.
 * A two-word value records the deeper of its words as the provenance, so
 * serialization walks the path the line really took.
 *
 * @tparam T     Field type.
 * @param field  Target registry field.
 * @param ctx    Execution context.
 * @param toks   The run starting at the value's first word; empty or null-led returns false.
 * @return True if the field was updated.
 */
template <typename T>
requires config::IsAtomicField<typename T::Field> || config::IsOptionalAtomicField<typename T::Field> || config::IsValueField<typename T::Field>
bool setFieldValue(T field, cli::Context& ctx, std::span<Token*> toks)
{
    if (handleValueReset(field, ctx))
        return true;

    using type = typename T::Field::type;

    type value{};
    const size_t used = takeValue(value, toks);
    if (!used) return false;

    field.set(value, valueNode(toks, used));
    return true;
}

/**
 * @brief Translates one or two tokens into one element of a tuple-typed list entry.
 *
 * @tparam T     Element type within the tuple.
 * @param field  Output element reference.
 * @param t      First token pointer; returns false if null.
 * @param extra  Second token, or null where the value was spelled with one word.
 * @return True if translation succeeded.
 */
template <typename T>
inline bool setTupleElement(T& field, Token* t, Token* extra = nullptr)
{
    Token* words[2] = {t, extra};
    return takeValue(field, std::span<Token*>(words, extra ? 2 : 1)) > 0;
}

/// @brief True when T is a std::optional, whose members compare by presence.
template <typename T>
struct isOptional : std::false_type {};

template <typename T>
struct isOptional<std::optional<T>> : std::true_type {};

/**
 * @brief The std::optional<T> a tuple member actually is, whether stored
 * bare or wrapped in IGNOR() (OspfNeighbor::cost and friends -- the same
 * "wrapper only changes how the entry compares" reasoning as IgnoredBool),
 * or void when the member is neither.
 */
template <typename T>
struct OptionalInside { using type = void; };

template <typename T>
struct OptionalInside<std::optional<T>> { using type = std::optional<T>; };

template <typename T>
requires config::IsIgnoreCompare<T> && isOptional<typename T::type>::value
struct OptionalInside<T> { using type = typename T::type; };

template <typename T>
using OptionalInsideT = typename OptionalInside<T>::type;

/// @brief True when T is a std::optional, bare or seen through IGNOR().
template <typename T>
concept IgnoredOptional = !std::is_void_v<OptionalInsideT<T>>;

/**
 * @brief Matches a tuple entry against a pattern, member by member.
 *
 * Identifies which stored entry a command refers to, which is not the same as
 * asking whether two entries are equal. A command names as much of an entry as
 * it needs to, so members the caller left out must not disqualify a match:
 *
 * - An optional member matches when @p rhs did not ask for it. Only a member
 *   the pattern actually carries has to agree.
 * - An IGNOR-wrapped member never participates. The wrapper marks a member
 *   that is carried along rather than identifying, so it is skipped whatever
 *   it holds.
 * - Every other member must be equal.
 *
 * @param lhs The stored entry being tested.
 * @param rhs The pattern built from the command line.
 * @return True when @p lhs is the entry @p rhs names.
 */
template <size_t I = 0, typename Tuple>
bool compareTuple(const Tuple& lhs, const Tuple& rhs)
{
    if constexpr (I < config::tup::sizeV<Tuple>)
    {
        using Elem = config::tup::ElementAt<Tuple, I>;

        if constexpr (isOptional<Elem>::value)
        {
            const auto& lhsOpt = config::tup::get<I>(lhs);
            const auto& rhsOpt = config::tup::get<I>(rhs);

            if (rhsOpt.has_value() && lhsOpt != rhsOpt)
                return false;
        }
        else if constexpr (!config::IsIgnoreCompare<Elem>)
        {
            if (config::tup::get<I>(lhs) != config::tup::get<I>(rhs))
                return false;
        }

        return compareTuple<I + 1>(lhs, rhs);
    }

    return true;
}

/**
 * @brief Inserts, updates, or removes an entry in a list-typed registry field.
 *
 * On negate or default, erases entries matching `tup` by equality (or tuple
 * comparison for tuple node types). Otherwise, updates the first matching
 * entry in place or appends a new one.
 *
 * @tparam T     List field type satisfying `IsListField`.
 * @param field  Target list field.
 * @param ctx    Execution context carrying the negate/default flags.
 * @param tup    Node value to insert, update, or remove.
 * @return Always returns true.
 */
template <typename T>
requires config::IsListField<typename T::Field>
bool setListEntry(T& field, cli::Context& ctx, typename T::Field::element& tup,
                  uint32_t cmdIdx = config::NO_COMMAND_INDEX)
{
    using type = typename T::Field::element;

    auto matches = [&](const type& entry) {
        if constexpr (IsTuple<type>::value)
            return compareTuple(entry, tup);
        else
            return entry == tup;
    };

    if (ctx.negate || ctx.defaulted)
    {
        field.eraseMatching(matches);
        return true;
    }

    field.addMatching(matches, tup, cmdIdx);

    return true;
}

/**
 * @brief Writes or clears the single value a value-typed tuple field holds.
 *
 * The value-field counterpart of @ref setListEntry. A value tuple is one
 * value, not a set of them, so there is nothing to search: negate and default
 * clear the field outright rather than erasing a matching entry.
 *
 * @tparam T     Value field type satisfying `IsValueField`.
 * @param field  Target value field.
 * @param ctx    Execution context carrying the negate/default flags.
 * @param tup    Value to store.
 * @return Always returns true.
 */
template <typename T>
requires config::IsValueField<typename T::Field>
bool setValueEntry(T& field, cli::Context& ctx, typename T::Field::type& tup,
                   uint32_t cmdIdx = config::NO_COMMAND_INDEX)
{
    if (ctx.negate)
        field.unset();
    else if (ctx.defaulted)
        field.setDefault();
    else
        field.set(tup, cmdIdx);

    return true;
}

/**
 * @brief Inserts or removes a keyed entry in an owned-list registry field.
 *
 * On negate or default, erases the entry identified by `key`. Otherwise,
 * calls `emplaceBack` to insert or return the existing entry.
 *
 * @tparam T     Owned list field type satisfying `IsOwnedListField`.
 * @param field  Target owned list field.
 * @param ctx    Execution context.
 * @param key    Key identifying the child entry.
 */
template <typename T>
requires config::IsOwnedListField<typename T::Field>
void setOwnedField(T& field, cli::Context& ctx, typename T::Field::key& key,
                   uint32_t cmdIdx = config::NO_COMMAND_INDEX)
{
    if (ctx.negate || ctx.defaulted)
    {
        field.erase(key);
        return;
    }

    field.emplaceBack(key, cmdIdx);
}


/**
 * @brief True when the line carries a two-word value of any of the double types.
 *
 * Asked by show, which has no field to read a type from: it only needs to know whether the line named an
 * argument, so every type @ref DoubleKeyed admits is read with @ref takeValue from each position.
 *
 * @param toks The line's tokens.
 * @return True if some position reads as a two-word value.
 */
inline bool carriesDoubleValue(std::span<Token*> toks)
{
    auto reads = [&]<typename T>(size_t at)
    {
        T value{};
        return takeValue(value, toks.subspan(at)) == 2;
    };

    for (size_t at = 0; at < toks.size(); ++at)
        if (reads.template operator()<interface::InterfaceKey>(at)
            || reads.template operator()<types::IPPrefix>(at)
            || reads.template operator()<types::IPv4Prefix>(at))
            return true;

    return false;
}

/**
 * @brief Builds an owned-list key from the tokens that carry it.
 *
 * Some keys span two tokens -- an InterfaceKey is the type and the number,
 * as in `interface GigabitEthernet 1` -- and the single-token translation
 * rejects those outright rather than partially, so the arity is decided from
 * the key type rather than from how many tokens the line happened to carry.
 *
 * The value is located by its last pattern token (`1` here); @ref valueStart
 * steps back to the literal first word (`GigabitEthernet`) for a double-keyed
 * type, and @ref takeValue reads from there.
 */
template <typename Key>
bool resolveKey(std::span<Token*> toks, Key& key)
{
    for (size_t idx = toks.size(); idx > 0; --idx)
    {
        const Token* t = toks[idx - 1];
        if (!t || t->pattern == P_NONE) continue;

        return takeValue(key, toks.subspan(valueStart<Key>(idx - 1))) > 0;
    }

    return false;
}
}

#endif // TOKEN_TRANSLATION_HPP
