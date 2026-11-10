/**
 * @file ExecutorUtils.hpp
 * @brief Token-to-field translation helpers used by the executor.
 * @ingroup CLI_PARSER
 */

#ifndef EXECUTOR_UTILS_HPP
#define EXECUTOR_UTILS_HPP

#include <type_traits>
#include <IPAddress.h>
#include "cli/session/CliUtils.h"
#include "registry/config/ConfigTypes.hpp"
#include "registry/config/ConfigDefaultTable.hpp"
#include "registry/config/ConfigFieldResolver.hpp"
#include "cli/session/TreeNavigator.hpp"
#include "cli/modes/Context.hpp"
#include "cli/modes/Mode.hpp"
#include "cli/session/Token.hpp"

/**
 * @namespace cli::execution::utils
 * @brief Token-to-field translation helpers for CLI command handlers.
 *
 * Stateless, header-only templates that turn raw CLI tokens into typed config values and apply
 * negate/default semantics to registry fields. The layers, from the bottom: concepts naming which field
 * shapes can be written from tokens and which values take two words; @ref translateValue and friends;
 * the setters, which honour the context's negate and default flags; and @ref visitBound, which turns the
 * runtime registry and field ids on a @ref cli::tree::CommandNode back into a typed accessor.
 */
namespace cli::execution::utils
{

/// @brief True when T is a tuple-schema type or a bare std::tuple (see the specialization below).
template <typename T>
struct IsTuple : std::bool_constant<config::hasTupleSchemaV<T>> {};

/**
 * @brief True when a field's value can be written from a single token.
 *
 * Necessary but not sufficient: set() compares old against new to decide whether to fire the applier, so a
 * value type without operator!= cannot be written at all. A tuple-schema value (BgpLocalAs and friends) is
 * excluded even though std::tuple satisfies the requires-clause: translateValue has no single-token
 * spelling for it (TupleStaging.hpp fills one member by member), so a bare or gating node is left with
 * nothing to do rather than failing, as execute()'s fallthrough already treats a routing-only keyword.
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
 * A tuple entry is assembled from members named across the line (see TupleStaging.hpp); a scalar entry is
 * the token itself and is appended where it is read. Equality is required because setListEntry searches
 * the list before appending.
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
 * Two-word spelling is a habit of the grammar, not of the type: `summary-metric` takes a prefix as
 * `10.0.0.0 255.255.255.0` under one placeholder and as `10.0.0.0/24` under its sibling, and both write
 * the same member. So the arity is counted from what was staged, and a lone token falls through to the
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
 * A live field's commandIndex is walked upward by CommandPathIndex::buildWords, so it must be the leaf the
 * line reached ("<Ethernet>", not the keyword above it) or the walk misses what sits below the recorded
 * node. Mirrors deepestMember in TupleStaging.hpp.
 *
 * @param t1 First token, or null.
 * @param t2 Second token, or null.
 * @return The node index of the deeper token, or config::NO_COMMAND_INDEX if both are null.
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
 * @param t2     Second token pointer, or null where the value was spelled with one word.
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

/// @brief The std::optional<T> a tuple member is, bare or wrapped in IGNOR(), or void when it is neither.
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
 * Identifies which stored entry a command refers to, which is not the same as equality: a command names as
 * much of an entry as it needs. An optional member matches when @p rhs did not ask for it, an IGNOR-wrapped
 * member never participates, and every other member must be equal.
 *
 * @param lhs The stored entry being tested.
 * @param rhs The pattern built from the command line.
 * @return True when @p lhs is the entry @p rhs names.
 */
template <size_t I = 0, typename Tuple>
bool compareTuple(const Tuple& lhs, const Tuple& rhs)
{
    using TupleBase = config::TupleBaseOf<Tuple>;

    if constexpr (I < std::tuple_size_v<TupleBase>)
    {
        using Elem = std::tuple_element_t<I, TupleBase>;

        if constexpr (isOptional<Elem>::value)
        {
            const auto& lhsOpt = std::get<I>(lhs);
            const auto& rhsOpt = std::get<I>(rhs);

            if (rhsOpt.has_value() && lhsOpt != rhsOpt)
                return false;
        }
        else if constexpr (!config::IsIgnoreCompare<Elem>)
        {
            if (std::get<I>(lhs) != std::get<I>(rhs))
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
 * Some keys span two tokens (an InterfaceKey is `GigabitEthernet` then `1`), and the single-token
 * translation rejects those outright, so the arity comes from the key type. A double key's first half is a
 * literal keyword (P_NONE) that scanning for a pattern token would never find; it is the token right
 * before @p last.
 *
 * @tparam Key  Owned-list key type.
 * @param toks  The run of tokens carrying the key.
 * @param key   Output parameter populated on success.
 * @return True if the key could be built.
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

/**
 * @brief Extends a value run over a repeat binding of the same field slot.
 *
 * A two-word value binds twice (`GigabitEthernet` names the field from the type node, `1` again from the
 * number below) with the same regId and regExt, so the second token is the rest of this command and
 * @ref runEnd must not end the run there. Only one extra token is taken, so a genuinely repeated command
 * is not swallowed.
 *
 * @param toks  The line's tokens.
 * @param start Index of the run's first token.
 * @param end   Index one past the run as @ref runEnd found it.
 * @return The extended end index.
 */
inline size_t nextSegment(std::span<Token*> toks, size_t start, size_t end)
{
    if (end >= toks.size() || end != start + 1) return end;

    const Token* headTok = toks[start];
    const Token* nextTok = toks[end];

    if (!nextTok || !headTok || !nextTok->hasNode()) return end;

    const tree::CommandNode& head = headTok->node.node();
    const tree::CommandNode& next = nextTok->node.node();

    if (head.regId != next.regId || head.regExt != next.regExt) return end;

    return end + 1;
}

/**
 * @brief Points a deferred token at whichever of it or its resolver is the more complete command.
 *
 * A deferred word and its resolver are two halves of one command split across the line (`area 5` holds
 * the key, the `<cr>` or literal names the value). Config, enum, pattern and value are checked
 * independently: a side that alone carries one contributes it, and where both carry it they must agree.
 * Token::node is a cursor at one existing node, never a synthesis, so the merge works only when one side is a
 * strict superset of the other; any disagreement refuses it rather than guess.
 *
 * @param tok The deferred token.
 * @param r   Its candidate resolver.
 * @return True when @p tok now stands for both, so the caller must not also walk @p r.
 */
inline bool mergeDeferredResolver(Token& tok, Token& r)
{
    const tree::CommandNode& d = tok.node.node();
    const tree::CommandNode& rn = r.node.node();

    // config: the bound field itself.
    const bool dHasConfig = d.hasConfig();
    const bool rHasConfig = rn.hasConfig();
    if (dHasConfig && rHasConfig && d.regId != rn.regId) return false;

    // enum: which member the field is set to, meaningless without config.
    const bool dHasEnum = d.hasEnumChange();
    const bool rHasEnum = rn.hasEnumChange();
    if (dHasEnum && rHasEnum && d.regExt != rn.regExt) return false;

    // pattern: the placeholder class a matched word belongs to.
    const Pattern dPattern = tok.pattern;
    const Pattern rPattern = r.pattern;
    const bool dHasPattern = dPattern != P_NONE;
    const bool rHasPattern = rPattern != P_NONE;
    if (dHasPattern && rHasPattern && dPattern != rPattern) return false;

    if (rHasConfig && !dHasConfig)
        tok.node = r.node;
    if (rHasEnum && !dHasEnum)
        tok.enumIdx = r.enumIdx;
    if (rHasPattern && !dHasPattern)
    {
        tok.pattern = r.pattern;
        tok.value = r.value;
    }

    tok.nodeIdx = r.nodeIdx;

    return true;
}

/**
 * @brief Pairs every deferred token with its resolver and returns the line rebuilt so each command indexes through one token.
 *
 * The pre-pass Executor::execute runs before grouping by scope: the two halves (`area 5` and the resolver
 * naming its field) can appear in either order anywhere on the line. A free function so
 * @ref action::ActionRegistry::dispatch runs the same pairing over an action's remaining tokens and the two
 * cannot drift apart.
 *
 * @param tokens The matched line.
 * @return Pointers into @p tokens in run order, with merged pairs collapsed to one token.
 */
inline std::vector<Token*> pairDeferredTokens(std::span<Token> tokens)
{
    std::vector<Token*> toks;
    toks.reserve(tokens.size());

    std::vector<bool> resolverClaimed(tokens.size(), false);

    for (size_t i = 0; i < tokens.size(); i++)
    {
        Token& tok = tokens[i];

        if (tok.deferred()
            && (tok.registryFlagged() || tok.isTraverse() || tok.modeFlagged()
                || tok.bitMapFlag() || tok.tupChange()))
        {
            toks.push_back(&tok);

            const uint16_t deferKey = tok.node.node().deferKey();
            for (size_t x = tokens.size(); x-- > 0; )
            {
                Token& r = tokens[x];

                if (!resolverClaimed[x] && r.resolver() && r.node.node().deferKey() == deferKey)
                {
                    resolverClaimed[x] = true;
                    if (!mergeDeferredResolver(tok, r)) toks.push_back(&r);
                    break;
                }
            }
            continue;
        }

        if (tok.resolver()) continue;

        if (!tok.deferred())
        {
            toks.push_back(&tok);
            continue;
        }

        const uint16_t deferKey = tok.node.node().deferKey();
        for (size_t x = i + 1; x < tokens.size(); x++)
        {
            Token& r = tokens[x];
            if (resolverClaimed[x] || !r.resolver() || r.node.node().deferKey() != deferKey) continue;

            bool claimed = false;
            for (size_t y = i + 1; y < x; y++)
            {
                if (tokens[y].deferred() && tokens[y].node.node().deferKey() == deferKey)
                {
                    claimed = true;
                    break;
                }
            }
            if (claimed) break;

            resolverClaimed[x] = true;
            if (!mergeDeferredResolver(tok, r))
            {
                // Two different fields on one word: each writes its own.
                toks.push_back(&tok);
                toks.push_back(&r);
            }
            else
            {
                if (!r.node.node().hasConfig()
                    && !tok.registryFlagged() && !tok.isTraverse() && !tok.modeFlagged()
                    && !tok.bitMapFlag() && !tok.tupChange())
                    tok.deferredWrite = true;
                toks.push_back(&tok);
            }
            break;
        }
    }

    return toks;
}

/**
 * @brief End of the run starting at @p i, stopping before the next command.
 *
 * A run is one command and the tokens that feed it; it ends at a token matching @p head, one that binds a
 * field, one resolving a deferred key, or one that renders a show format.
 *
 * @tparam Pred Predicate over a token naming the kind of run being scanned (as Token::modeFlagged is for a mode change).
 * @param toks  The line's tokens.
 * @param i     Index of the run's first token.
 * @param head  Starts a new run when it matches.
 * @return Index one past the run, or toks.size() when it reaches the end.
 */
template <typename Pred>
size_t nextBound(std::span<Token*> toks, size_t i, Pred head)
{
    for (++i; i < toks.size(); ++i)
        if (toks[i] && ((toks[i]->*head)() || toks[i]->hasNode() || toks[i]->resolver() || toks[i]->isShow())) break;

    return i;
}

/**
 * @brief Visits one field of one registry, once the type is known.
 *
 * ENUM comes from the registry list walk, so past this point the runtime id never appears. A registry with
 * no ConfigRegistryOf specialization (a templated one such as PrefixListRegistry<P> has no single type for
 * the void* to be cast to) refuses rather than failing to compile. Every registry, Global included, is
 * reached through the scope the mode stands in: the tag check confines a command to its mode's registry, and
 * a command naming another scope gets there by rescoping.
 *
 * @tparam ENUM Registry enum whose field is visited.
 * @param ctx   Execution context pointing at the registry.
 * @param field Index of the field within the registry.
 * @param fn    Callable invoked with the field's accessor.
 * @return False if the registry cannot be resolved or the tag check fails.
 */
template <typename ENUM, typename Fn>
bool visitOne(cli::Context& ctx, uint16_t field, Fn& fn)
{
    if constexpr (config::hasConfigRegistryV<ENUM>)
    {
        if (field >= config::registrySlotsV<ENUM>) return false;

        if (!ctx.ctx) return false;

        if (ctx.ctxRegistry != Context::NO_REGISTRY
            && ctx.ctxRegistry != config::registryIdV<ENUM>)
            return false;

        static_cast<config::ConfigRegistryOfT<ENUM>*>(ctx.ctx)->visit(field, fn);
        return true;
    }
    else
    {
        return false;
    }
}

/**
 * @brief Collapses a deferred owned-list traverse: default-constructs the key, emplaces, and rescopes ctx onto it.
 *
 * Called by visitBound() when ctx carries a pending field left by a traverse that named no key (see
 * handleTraverse()). Resolving a field or descending further needs a concrete instance, so the deferred
 * emplaceBack() runs on first such use rather than never.
 *
 * @param ctx   Context whose ctx/ctxRegistry still point at the parent registry that owns the pending field.
 * @param field Enum index of the pending field within that registry.
 * @return False when the field's validator rejected the default-constructed key; ctx stays on the parent,
 *         so the caller must not dereference ctx.ctx expecting the child registry.
 */
inline bool collapsePendingField(cli::Context& ctx, uint8_t field)
{
    ctx.pendingCtxField = Context::NO_FIELD;
    bool ok = false;
    auto fn = [&]<typename Visited>(Visited&& accessor)
    {
        using V = std::remove_cvref_t<Visited>;
        if constexpr (requires { typename V::Field; })
        {
            using Field = typename V::Field;
            if constexpr (config::IsOwnedListField<Field>)
            {
                using Key = typename Field::key;
                static_assert(std::is_default_constructible_v<Key>,
                              "a field left pending must have a default-constructible key");
                auto* moved = accessor.emplaceBack(Key{}, config::NO_COMMAND_INDEX);
                if (!moved) return;

                ctx.rescope(static_cast<void*>(moved),
                    TreeNavigator::registryIdOf<std::remove_reference_t<decltype(*moved)>>());
                ok = true;
            }
        }
    };

    config::forEachRegistryId(config::RegistryEntries{}, [&]<typename Entry>()
    {
        using ENUM = typename Entry::type;
        if (config::registryIdV<ENUM> == ctx.ctxRegistry)
            visitOne<ENUM>(ctx, field, fn);
    });

    return ok;
}

/**
 * @brief Calls @p fn with the accessor for the field @p n binds.
 *
 * The registry comes from the node's regId, not the context, since ctx is an untagged void* and recovering
 * the type from that id is the one thing it cannot do itself. It lives here rather than beside the registry
 * list because the erasure is the CLI's doing. @p fn is instantiated once per field of the named registry,
 * so it must compile against all of them; kinds it does not handle should do nothing.
 *
 * @tparam Fn Callable taking the field accessor.
 * @param ctx Execution context.
 * @param n   Node whose registry and field ids are resolved.
 * @param fn  Callable invoked with the accessor.
 * @return False if the node binds no resolvable field.
 */
template <typename Fn>
bool visitBound(cli::Context& ctx, const tree::CommandNode& n, Fn&& fn)
{
    if (!n.hasConfig() && !n.hasTraverse()) return false;

    const uint16_t reg = n.fieldRegistryId();
    if (reg >= config::registryCount) return false;

    const uint16_t field = n.enumIndex();

    if (ctx.pendingCtxField != Context::NO_FIELD && !collapsePendingField(ctx, ctx.pendingCtxField))
        return false;

    bool ok = false;
    config::forEachRegistryId(config::RegistryEntries{}, [&]<typename Entry>()
    {
        using ENUM = typename Entry::type;
        if (config::registryIdV<ENUM> == reg)
            ok = visitOne<ENUM>(ctx, field, fn);
    });

    return ok;
}

/// @brief The mode a mode-change node enters.
inline CliMode modeOf(const tree::CommandNode& n)
{
    return static_cast<CliMode>(n.regExt);
}
}

#endif // EXECUTOR_UTILS_HPP
