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
 * choice, and @ref translateEitherArity takes whichever was staged.
 */
template <typename T>
concept DoubleValued =
    DoubleKeyed<T>
 || (config::IsIgnoreCompare<T> && DoubleKeyed<std::remove_cvref_t<decltype(std::declval<T&>().value)>>);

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
 * @brief Translates however many tokens a double-valued type actually arrived with.
 *
 * A type being spelled with two words is a habit of the grammar, not a property
 * of the type: `summary-metric` takes a prefix as `10.0.0.0 255.255.255.0` under
 * one placeholder and as `10.0.0.0/24` under the sibling beside it, and both
 * write the same member. So the arity is counted from what was staged rather
 * than deduced from the destination, and a lone token falls through to the
 * single-token translation, which already reads CIDR.
 *
 * @tparam T     Destination type.
 * @param value  Output parameter populated on success.
 * @param t1     First token; null means nothing was staged and the call fails.
 * @param t2     Second token, or null where the value was spelled with one word.
 * @return True if translation succeeded.
 */
template <typename T>
bool translateEitherArity(T& value, const Token* t1, const Token* t2)
{
    if (!t1) return false;
    if (!t2) return translateValue(value, *t1);
    return translateDoubleValue(value, *t1, *t2);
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
 * @brief Translates a single token into a registry field value.
 *
 * Checks negate/default flags first via @ref handleValueReset. If neither is
 * set, translates the token via @ref translateValue and stores the
 * result with `field.set()`.
 *
 * @tparam T     Field type.
 * @param field  Target registry field.
 * @param ctx    Execution context.
 * @param t      Token pointer; may be null (returns false if translation is needed but token is absent).
 * @return True if the field was updated by any means.
 */
template <typename T>
requires config::IsAtomicField<typename T::Field> || config::IsOptionalAtomicField<typename T::Field> || config::IsValueField<typename T::Field>
bool setFieldValue(T field, cli::Context& ctx, const Token* t)
{
    if (handleValueReset(field, ctx))
        return true;

    using type = typename T::Field::type;

    if (!t) return false;

    type value{};
    if (!translateValue(value, *t))
        return false;

    field.set(value, t->node.nodeIndex());
    return true;
}

/**
 * @brief Translates a token into a registry field, falling back to the default on failure.
 *
 * Calls @ref setFieldValue; if that returns false (token missing or invalid),
 * calls `field.setDefault()` so the field always ends up with a valid value.
 *
 * @tparam T     Field type.
 * @param field  Target registry field.
 * @param ctx    Execution context.
 * @param t      Token pointer; may be null.
 */
template <typename T>
requires config::IsAtomicField<typename T::Field> || config::IsOptionalAtomicField<typename T::Field> || config::IsValueField<typename T::Field>
void setFieldValueWithFallback(T field, cli::Context& ctx, const Token* t)
{
    if (!setFieldValue(field, ctx, t))
        field.setDefault();
}

/**
 * @brief Translates a single token into a raw (non-field) value.
 *
 * Unlike @ref setFieldValue, this operates on a plain value rather than a
 * registry field and has no negate/default handling.
 *
 * @tparam T     Destination value type.
 * @param value  Output parameter.
 * @param t      Token pointer; returns false if null.
 * @return True if translation succeeded.
 */
template <typename T>
inline bool setValue(T& value, const Token* t)
{
    if (!t) return false;
    return translateValue(value, *t);
}

/**
 * @brief The deeper of two tokens' own nodes, for recording which one to serialize from.
 *
 * Mirrors TupleStaging.hpp's deepestMember for the same reason: a live field's
 * commandIndex is walked purely upward by CommandPathIndex::buildWords, so it
 * has to be the leaf the line actually reached ("<Ethernet>", the number, not
 * "Ethernet", the keyword above it) or the walk starts mid-tree and misses
 * whatever sits below the recorded node on the real path.
 */
inline uint32_t deeperNode(const Token* t1, const Token* t2)
{
    if (!t1) return t2 ? t2->node.nodeIndex() : config::NO_COMMAND_INDEX;
    if (!t2) return t1->node.nodeIndex();

    const size_t depth1 = t1->node.depth();
    const size_t depth2 = t2->node.depth();

    return (depth2 > depth1 ? t2 : t1)->node.nodeIndex();
}

/**
 * @brief Translates two tokens into a composite registry field value.
 *
 * Used for commands whose single config field requires two CLI tokens (e.g.,
 * interface type + number, address + mask). Checks negate/default flags first.
 *
 * @tparam T     Field type.
 * @param field  Target registry field.
 * @param ctx    Execution context.
 * @param t1     First token pointer; returns false if null.
 * @param t2     Second token pointer, or null where the value was spelled with
 *               one word.
 * @return True if the field was updated.
 */
template <typename T>
requires config::IsAtomicField<typename T::Field> || config::IsOptionalAtomicField<typename T::Field> || config::IsValueField<typename T::Field>
bool setDoubleFieldValue(T field, cli::Context& ctx, const Token* t1, const Token* t2)
{
    if (handleValueReset(field, ctx))
        return true;

    using type = typename T::Field::type;

    type value{};
    if (!translateEitherArity(value, t1, t2))
        return false;

    field.set(value, deeperNode(t1, t2));
    return true;
}

/**
 * @brief Translates two tokens into a composite registry field, falling back to default on failure.
 *
 * @tparam T     Field type.
 * @param field  Target registry field.
 * @param ctx    Execution context.
 * @param t1     First token pointer.
 * @param t2     Second token pointer.
 */
template <typename T>
requires config::IsAtomicField<typename T::Field> || config::IsOptionalAtomicField<typename T::Field> || config::IsValueField<typename T::Field>
void setDoubleFieldValueWithFallback(T& field, cli::Context& ctx, const Token* t1, const Token* t2)
{
    if (!setDoubleFieldValue(field, ctx, t1, t2))
        field.setDefault();
}

/**
 * @brief Translates two tokens into a raw composite value.
 *
 * @tparam T     Destination composite type.
 * @param value  Output parameter.
 * @param t1     First token pointer; returns false if null.
 * @param t2     Second token pointer, or null where the value was spelled with
 *               one word.
 * @return True if translation succeeded.
 */
template <typename T>
inline bool setDoubleValue(T& value, const Token* t1, const Token* t2)
{
    return translateEitherArity(value, t1, t2);
}

/**
 * @brief Translates a single token into one element of a tuple-typed list entry.
 *
 * @tparam T     Element type within the tuple.
 * @param field  Output element reference.
 * @param t      Token pointer; returns false if null.
 * @return True if translation succeeded.
 */
template <typename T>
inline bool setTupleElement(T& field, Token* t = nullptr)
{
    if (!t) return false;
    return translateValue(field, *t);
}

/**
 * @brief Translates two tokens into one composite element of a tuple-typed list entry.
 *
 * @tparam T     Composite element type.
 * @param field  Output element reference.
 * @param t1     First token pointer; returns false if null.
 * @param t2     Second token pointer, or null where the value was spelled with
 *               one word.
 * @return True if translation succeeded.
 */
template <typename T>
inline bool setDoubleTupleElement(T& field, Token* t1, Token* t2)
{
    return translateEitherArity(field, t1, t2);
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
 * @brief Builds an owned-list key from the tokens that carry it.
 *
 * Some keys span two tokens -- an InterfaceKey is the type and the number,
 * as in `interface GigabitEthernet 1` -- and the single-token translation
 * rejects those outright rather than partially, so the arity is decided from
 * the key type rather than from how many tokens the line happened to carry.
 *
 * @p last is the pattern token that carries the value, same as the
 * single-token case -- `1` here. A double-keyed type also needs @p prev, but
 * that half is a literal keyword (`GigabitEthernet`), not a placeholder, so
 * it is P_NONE and would never be found by scanning for another pattern
 * token; it is simply whatever token sits right before @p last instead.
 */
template <typename Key>
bool resolveKey(std::span<Token*> toks, Key& key)
{
    Token* last = nullptr;
    size_t lastPos = 0;
    for (size_t idx = toks.size(); idx > 0; --idx)
    {
        Token* t = toks[idx - 1];
        if (!t || t->pattern == P_NONE) continue;
        last = t;
        lastPos = idx - 1;
        break;
    }

    if (!last) return false;

    if constexpr (DoubleKeyed<Key>)
    {
        if (lastPos == 0) return false;

        Token* prev = toks[lastPos - 1];
        if (!prev) return false;

        return utils::translateDoubleValue(key, *prev, *last);
    }
    else
    {
        return utils::translateValue(key, *last);
    }
}
}

#endif // TOKEN_TRANSLATION_HPP
