/**
 * @file Reflection.hpp
 * @brief Compile-time reflection core for action registries: name -> hash -> handler.
 * @ingroup ACTION
 */

#ifndef ACTION_REFLECTION_HPP
#define ACTION_REFLECTION_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <string_view>
#include <utility>
#include <vector>

#include "utils/TokenHash.hpp"

namespace action::refl
{
/// @brief The suffix every generated handler carries; it is the whole registration.
inline constexpr std::string_view handlerSuffix = "_FN";

/// @brief True when @p name is the identifier of a generated handler.
consteval bool isHandlerName(std::string_view name)
{
    return name.size() > handlerSuffix.size() &&
           name.substr(name.size() - handlerSuffix.size()) == handlerSuffix;
}

/**
 * @brief Every handler function declared in a handlers namespace, in declaration order.
 *
 * Members that are not functions, or that are not named `<ENTRY>_FN`, are skipped
 * rather than rejected, so a handler namespace can carry helpers of its own.
 *
 * @param ns Reflection of the namespace to inspect.
 * @return The reflected handler functions, in the order they were declared.
 */
consteval std::vector<std::meta::info> handlersOf(std::meta::info ns)
{
    std::vector<std::meta::info> out;
    for (std::meta::info member : std::meta::members_of(ns, std::meta::access_context::unchecked()))
        if (std::meta::is_function(member) && std::meta::has_identifier(member) &&
            isHandlerName(std::meta::identifier_of(member)))
            out.push_back(member);
    return out;
}

/**
 * @brief The handler functions of @p NS, materialized once per translation unit.
 *
 * Every question below starts from this list, and re-deriving it per handler
 * would make a registry with N entries cost N scans of its namespace per
 * instantiation. Materializing it into static storage makes each later lookup
 * an index into an array.
 */
template <std::meta::info NS>
inline constexpr auto handlerTable = std::define_static_array(handlersOf(NS));

/// @brief Number of handlers @p NS declares.
template <std::meta::info NS>
consteval std::size_t handlerCount()
{
    return handlerTable<NS>.size();
}

/// @brief The declared identifier of handler @p I, e.g. `SHOW_VERSION_FN`.
template <std::meta::info NS, std::size_t I>
consteval std::string_view handlerIdentifier()
{
    return std::meta::identifier_of(handlerTable<NS>[I]);
}

/**
 * @brief The action name of handler @p i: its identifier without the `_FN` suffix.
 *
 * This is the string the grammar's entry word hashes to, so it is what ties a
 * typed command word to the function that runs it. The index is a runtime value
 * here because @ref makeHashes walks the whole list in one pass.
 */
template <std::meta::info NS>
consteval std::string_view handlerName(std::size_t i)
{
    const std::string_view id = std::meta::identifier_of(handlerTable<NS>[i]);
    return id.substr(0, id.size() - handlerSuffix.size());
}

/// @brief The action name of handler @p I, answered at compile time.
template <std::meta::info NS, std::size_t I>
consteval std::string_view handlerName()
{
    return handlerName<NS>(I);
}

/// @brief FNV-1a of handler @p I's action name; the grammar's handle on the entry.
template <std::meta::info NS, std::size_t I>
consteval uint32_t handlerHash()
{
    return utils::tokenHash(handlerName<NS, I>());
}

/**
 * @brief The handler function @p I itself, as the entry pack element.
 *
 * Splicing needs a constant index, so this is index-templated; a runtime walk
 * of the handlers uses @ref handlerTable and @ref handlerName instead.
 */
template <std::meta::info NS, std::size_t I>
consteval auto handlerAt()
{
    return &[: handlerTable<NS>[I] :];
}

/**
 * @brief Every handler name hash of @p NS, followed by the hash of "COUNT".
 *
 * Parallel to the registry enum, which is what lets a typed entry word looked
 * up by hash land on the right index. The list is walked once here rather than
 * through @ref handlerHash per index, which would rescan the table each time.
 */
template <std::meta::info NS>
consteval auto makeHashes()
{
    constexpr auto handlers = handlerTable<NS>;
    std::array<uint32_t, handlers.size() + 1> out{};
    for (std::size_t i = 0; i < handlers.size(); ++i)
        out[i] = utils::tokenHash(handlerName<NS>(i));
    out[handlers.size()] = utils::tokenHash("COUNT");
    return out;
}

/**
 * @brief True when @p ENUM's enumerators and @p NS's handlers are the same names in the same order.
 *
 * The enum and the handler namespace are generated from one entry list, so they
 * agree by construction; this is what makes that construction checked instead
 * of assumed. It is the only thing that would catch an entry list edited so that
 * a name no longer lines up with its handler.
 *
 * @tparam ENUM The registry's entry enum.
 * @tparam NS   Reflection of the registry's handlers namespace.
 */
template <typename ENUM, std::meta::info NS>
consteval bool namesMatch()
{
    constexpr auto enumerators = std::define_static_array(std::meta::enumerators_of(^^ENUM));
    constexpr std::size_t entries = static_cast<std::size_t>(ENUM::COUNT);

    // The enum carries a trailing COUNT sentinel that names no entry.
    if (enumerators.size() != entries + 1 || handlerCount<NS>() != entries)
        return false;

    for (std::size_t i = 0; i < entries; ++i)
        if (std::meta::identifier_of(enumerators[i]) != handlerName<NS>(i))
            return false;
    return std::meta::identifier_of(enumerators[entries]) == "COUNT";
}

/// @brief The suffix a show entry's format accessor carries, e.g. `SHOW_VERSION_FORMAT`.
inline constexpr std::string_view formatSuffix = "_FORMAT";

/// @brief True when @p name is the identifier of a format accessor.
consteval bool isFormatName(std::string_view name)
{
    return name.size() > formatSuffix.size() &&
           name.substr(name.size() - formatSuffix.size()) == formatSuffix;
}

/// @brief Every format accessor @p ns declares, in declaration order.
consteval std::vector<std::meta::info> formatFnsOf(std::meta::info ns)
{
    std::vector<std::meta::info> out;
    for (std::meta::info member : std::meta::members_of(ns, std::meta::access_context::unchecked()))
        if (std::meta::is_function(member) && std::meta::has_identifier(member) && isFormatName(std::meta::identifier_of(member)))
            out.push_back(member);
    return out;
}

/// @brief The format accessors of @p NS, materialized once.
template <std::meta::info NS>
inline constexpr auto formatTable = std::define_static_array(formatFnsOf(NS));

/// @brief Files format accessor @p J under the handler it names, by the identifier both start with.
template <std::meta::info NS, std::size_t J>
consteval void assignFormat(std::array<std::string_view, handlerCount<NS>()>& out)
{
    const std::string_view id = std::meta::identifier_of(formatTable<NS>[J]);
    const std::string_view name = id.substr(0, id.size() - formatSuffix.size());
    for (std::size_t i = 0; i < out.size(); ++i)
        if (handlerName<NS>(i) == name)
        {
            out[i] = [: formatTable<NS>[J] :]();
            return;
        }
}

template <std::meta::info NS, std::size_t... Js>
consteval auto makeFormatsOver(std::index_sequence<Js...>)
{
    std::array<std::string_view, handlerCount<NS>()> out{};
    (assignFormat<NS, Js>(out), ...);
    return out;
}

/**
 * @brief The show formats of @p NS, one per handler in declaration order, empty for an entry that renders none.
 *
 * A format name is the one string reflection cannot read back off a constant, so each show entry declares it as a
 * `consteval` accessor beside its handler -- the accessor is a function, and a function can be spliced and called.
 */
template <std::meta::info NS>
consteval auto makeFormats()
{
    return makeFormatsOver<NS>(std::make_index_sequence<formatTable<NS>.size()>{});
}

/// @brief The entry-name hashes of @p NS, materialized once.
template <std::meta::info NS>
inline constexpr auto hashesOf = makeHashes<NS>();

/// @brief The show formats of @p NS, materialized once.
template <std::meta::info NS>
inline constexpr auto formatsOf = makeFormats<NS>();
}

#endif // ACTION_REFLECTION_HPP
