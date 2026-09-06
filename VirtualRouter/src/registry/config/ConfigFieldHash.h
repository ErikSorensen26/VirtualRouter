/**
 * @file RegistryFieldHash.h
 * @brief Non-template accessor for config::REGISTRY_FIELD_HASH's value.
 * @ingroup CONFIG
 *
 * config::REGISTRY_FIELD_HASH (ConfigFieldResolver.hpp) folds every registry's field
 * hashes into one constant, so computing it means including every concrete
 * registry header (via ConfigIncludes.hpp) -- ConfigFieldResolver.hpp alone costs several
 * seconds and hundreds of MB to instantiate from cold, almost entirely from that
 * pull, not from the id-list/visitor machinery around it. A caller that only
 * wants the *value* (a stale-cache check against a stored header, say) has no
 * reason to pay that cost itself: this declares it as an ordinary runtime
 * constant instead, computed once in RegistryFieldHash.cpp -- the one TU that
 * still pays the real cost -- and linked against everywhere else.
 *
 * Not `constexpr`: the value is still fixed at compile time (RegistryFieldHash.cpp
 * initializes it from the same constexpr config::listFieldHash() ConfigFieldResolver.hpp
 * always used), but exposing it here as anything other than an ordinary external
 * symbol would require this header to see the full expression, which defeats the
 * point. Callers needing it in a constant-expression context (none exist today)
 * still need ConfigFieldResolver.hpp's REGISTRY_FIELD_HASH directly.
 */

#ifndef CONFIG_REGISTRY_FIELD_HASH_H
#define CONFIG_REGISTRY_FIELD_HASH_H

#include <cstdint>

namespace config
{
/// @brief Same value as config::REGISTRY_FIELD_HASH, without requiring its cost to read.
extern const uint32_t REGISTRY_FIELD_HASH_VALUE;
}

#endif // CONFIG_REGISTRY_FIELD_HASH_H
