// KeyChain.cpp

#include "security/Encryption.hpp"
#include "KeyChain.h"

namespace security::authentication
{
bool KeyChain::validate(const uint8_t* hmac, uint8_t* computed, uint32_t keyId, const uint8_t* data, size_t size, const HmacType type) const
{
    auto key = findKey(keyId);
    if (!key.has_value() || !key->lifetime.acceptsNow(std::chrono::steady_clock::now()))
        return false;

    generateHMAC(
        computed,
        data,
        size,
        reinterpret_cast<const uint8_t*>(key.value().keyString.data()),
        key.value().keyString.size(),
        type
    );

    return std::memcmp(hmac, computed, static_cast<size_t>(type)) == 0;
}
} // namespace security::authentication
