// EigrpInterfaceAuth.cpp

#include <Global.h>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <optional>
#include <vector>
#include "AuthHandler.h"
#include "EigrpInterface.h"
#include "packet/headers/EigrpHeader.hpp"
#include "security/Encryption.hpp"
#include "security/keys/KeyChainManager.h"
#include "security/keys/KeyChain.h"
#include "registry/config/router/EigrpInterfaceRegistry.h"

namespace routing::eigrp
{
namespace
{
constexpr size_t EIGRP_CHECKSUM_OFFSET = 2;  // checksum field inside the EIGRP header
constexpr size_t EIGRP_CHECKSUM_SIZE = 2;
constexpr size_t AUTH_KEYID_OFFSET = 4;      // key id inside the auth TLV value
constexpr size_t AUTH_DIGEST_OFFSET = 20;    // digest inside the auth TLV value
} // namespace

AuthHandler::AuthHandler(config::EigrpInterfaceRegistry& configs, security::authentication::KeyChainManager& keyMgr) : configs(configs), keyMgr(keyMgr) {}

uint16_t AuthHandler::buildAuthTLV(uint8_t* out)
{
    config::EigrpAuthType authType = configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().load();
    if (authType == config::EigrpAuthType::NONE)
        return 0;

    uint16_t digestLen = 0;
    switch (authType)
    {
        case config::EigrpAuthType::MD5: digestLen = security::authentication::MD5_DIGEST_LENGTH; break;
        case config::EigrpAuthType::SHA256: digestLen = security::authentication::SHA256_DIGEST_LENGTH; break;
        default: return 0;
    }

    utils::write<uint16_t>(out, static_cast<uint16_t>(authType));
    utils::write<uint16_t>(out + 2, digestLen);
    std::memset(out + 4, 0, 16 + digestLen);

    if (authType == config::EigrpAuthType::SHA256 && configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().hasValue())
    {
        // The password stays in the config; the digest field is filled in by signPacket at transmit time.
        std::string keyPayload = configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().load();
        if (keyPayload.empty() || keyPayload.size() > 32)
            return 0;
    }

    return 20 + digestLen;
}

bool AuthHandler::validateAuth(const uint8_t* eigrpStart, size_t size, const packet::TLV16Option* authOpt, const types::IPAddress& source)
{
    if (configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().load() == config::EigrpAuthType::NONE)
        return true;
    if (!authOpt)
        return false;

    config::EigrpAuthType authType = static_cast<config::EigrpAuthType>(utils::read<uint16_t>(authOpt->value));
    uint16_t digestLen = utils::read<uint16_t>(authOpt->value + 2);

    if (authType != configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().load())
        return false;
    if (authType == config::EigrpAuthType::MD5 && (authOpt->valueSize != 36 || digestLen != 16))
        return false;
    if (authType == config::EigrpAuthType::SHA256 && (authOpt->valueSize != 52 || digestLen != 32))
        return false;

    // The digest must sit inside the packet that is being hashed.
    if (authOpt->value < eigrpStart + packet::EigrpHeader::fixedSize)
        return false;
    size_t digestOffset = static_cast<size_t>(authOpt->value - eigrpStart) + AUTH_DIGEST_OFFSET;
    if (digestOffset + digestLen > size)
        return false;

    // Hash a scratch copy so the received buffer is never modified.
    static thread_local std::vector<uint8_t> scratch;
    scratch.assign(eigrpStart, eigrpStart + size);
    // The checksum and digest fields are zeroed for hashing, as on the sending side.
    std::memset(scratch.data() + EIGRP_CHECKSUM_OFFSET, 0, EIGRP_CHECKSUM_SIZE);
    std::memset(scratch.data() + digestOffset, 0, digestLen);

    const uint8_t* received = eigrpStart + digestOffset;
    bool hasKeychain = configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().hasValue();

    if (authType == config::EigrpAuthType::MD5 && hasKeychain)
    {
        std::string chainName = configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().load();
        const auto* chain = keyMgr.lookup(chainName);
        if (!chain) return false;
        uint8_t computed[security::authentication::MD5_DIGEST_LENGTH];
        uint32_t keyId = utils::read<uint32_t>(authOpt->value + AUTH_KEYID_OFFSET);
        return chain->validate(received, computed, keyId, scratch.data(), size, security::authentication::HmacType::MD5);
    }
    else if (authType == config::EigrpAuthType::SHA256 && hasKeychain)
    {
        uint8_t computed[security::authentication::SHA256_DIGEST_LENGTH];
        std::string secret = configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().load();
        if (secret.empty() || secret.size() > 32) return false;
        // HMAC key: the secret followed by the raw IP source address.
        std::vector<uint8_t> key(secret.begin(), secret.end());
        if (source.isIPv4())
            std::copy(source.v4raw().begin(), source.v4raw().end(), std::back_inserter(key));
        else
            std::copy(source.v6raw().begin(), source.v6raw().end(), std::back_inserter(key));
        security::authentication::generateHMAC(
            computed,
            scratch.data(),
            size,
            key.data(),
            key.size(),
            security::authentication::HmacType::SHA256
        );
        return std::memcmp(received, computed, security::authentication::SHA256_DIGEST_LENGTH) == 0;
    }
    return false;
}

bool AuthHandler::signPacket(uint8_t* eigrpStart, size_t size, const types::IPAddress& source)
{
    config::EigrpAuthType authType = configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_MODE>().load();
    if (authType == config::EigrpAuthType::NONE)
        return true;
    if (size < packet::EigrpHeader::fixedSize)
        return false;

    size_t digestLen = authType == config::EigrpAuthType::MD5 ? security::authentication::MD5_DIGEST_LENGTH : security::authentication::SHA256_DIGEST_LENGTH;

    // Every packet we build puts the auth TLV first, right after the header, so there is no need to walk the TLVs.
    constexpr size_t TLV_HEADER_SIZE = 4;
    size_t tlvOffset = packet::EigrpHeader::fixedSize;
    size_t tlvLength = TLV_HEADER_SIZE + AUTH_DIGEST_OFFSET + digestLen;
    if (size < tlvOffset + tlvLength)
        return false;
    if (utils::read<uint16_t>(eigrpStart + tlvOffset) != EIGRP_OPTION_AUTHENTICATION || utils::read<uint16_t>(eigrpStart + tlvOffset + 2) != tlvLength)
        return false;

    size_t valueOffset = tlvOffset + TLV_HEADER_SIZE;
    size_t digestOffset = valueOffset + AUTH_DIGEST_OFFSET;
    if (!configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().hasValue())
        return false;
    std::string chainName = configs.get<&config::EigrpInterfaceRegistry::AUTHENTICATION_KEYCHAIN>().load();

    std::optional<security::authentication::KeyChain::Key> sendKey; // keeps the MD5 key string alive while it is hashed
    uint8_t sha256Key[32 + 16]; // secret (at most 32 bytes) followed by the source address (4 or 16 bytes)
    const uint8_t* keyPtr = nullptr;
    size_t keyLen = 0;
    security::authentication::HmacType hmacType;
    if (authType == config::EigrpAuthType::MD5)
    {
        const auto* chain = keyMgr.lookup(chainName);
        if (!chain) return false;
        sendKey = chain->getCurrentSendKey();
        if (!sendKey.has_value()) return false;
        // The key id is part of the hashed bytes, so it is written before hashing.
        utils::write<uint32_t>(eigrpStart + valueOffset + AUTH_KEYID_OFFSET, sendKey->keyId);
        // The MD5 key is the key-chain string as is.
        keyPtr = reinterpret_cast<const uint8_t*>(sendKey->keyString.data());
        keyLen = sendKey->keyString.size();
        hmacType = security::authentication::HmacType::MD5;
    }
    else
    {
        // SHA-256 uses the configured string as the secret, followed by the IP source address.
        if (chainName.empty() || chainName.size() > 32) return false;
        std::memcpy(sha256Key, chainName.data(), chainName.size());
        keyLen = chainName.size();
        if (source.isIPv4())
            keyLen = std::copy(source.v4raw().begin(), source.v4raw().end(), sha256Key + keyLen) - sha256Key;
        else
            keyLen = std::copy(source.v6raw().begin(), source.v6raw().end(), sha256Key + keyLen) - sha256Key;
        keyPtr = sha256Key;
        hmacType = security::authentication::HmacType::SHA256;
    }

    // The checksum and digest fields are zeroed for hashing; encapsulation fills in the checksum afterwards.
    std::memset(eigrpStart + EIGRP_CHECKSUM_OFFSET, 0, EIGRP_CHECKSUM_SIZE);
    std::memset(eigrpStart + digestOffset, 0, digestLen);

    // HMAC output must not overlap its input, so compute locally then copy into the digest field.
    uint8_t computed[security::authentication::SHA256_DIGEST_LENGTH];
    security::authentication::generateHMAC(
        computed,
        eigrpStart,
        size,
        keyPtr,
        keyLen,
        hmacType
    );
    std::memcpy(eigrpStart + digestOffset, computed, digestLen);
    return true;
}
} // namespace routing::eigrp
