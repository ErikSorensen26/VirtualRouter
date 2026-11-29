/**
 * @file AuthHandler.h
 * @brief EIGRP packet authentication (MD5 / SHA-256) for a single interface.
 */

#ifndef EIGRP_AUTH_HANDLER_H
#define EIGRP_AUTH_HANDLER_H

#include <cstdint>
#include <string>

namespace core { class Global; }
namespace processing { class PacketBuilder; }
namespace security { namespace authentication { class KeyChainManager; } }
namespace packet { struct TLV16Option; }
namespace types { struct IPAddress; }
namespace config { struct EigrpInterfaceRegistry; }

namespace routing::eigrp
{
enum class AuthType : uint16_t;
class EigrpInterface;

/**
 * @brief Handles EIGRP authentication TLV construction and validation for one
 *        interface.
 *
 * @c AuthHandler reads the authentication mode and key-chain configuration
 * from @c EigrpInterfaceRegistry and uses @c KeyChainManager to retrieve the
 * active key material.  It supports MD5 (classic TLV) and SHA-256 (HMAC)
 * authentication as defined in the EIGRP specification.
 *
 * @ingroup EIGRP_INTERFACE
 */
class AuthHandler
{
public:
    /**
     * @brief Constructs an AuthHandler for the given interface configuration.
     * @param iface  Interface-level EIGRP registry providing auth mode and
     *               key-chain name.
     * @param keyMgr Key-chain manager used to look up active keys.
     */
    AuthHandler(config::EigrpInterfaceRegistry& iface, security::authentication::KeyChainManager& keyMgr);

    /**
     * @brief Serialises an authentication TLV into @p out using the
     *        configured mode and current key.
     * @param out Destination buffer; must be large enough to hold the TLV.
     * @return Number of bytes written.
     */
    uint16_t buildAuthTLV(uint8_t* out);

    /**
     * @brief Validates the authentication TLV in a received EIGRP packet.
     *
     * The digest covers the EIGRP packet only (header and TLVs, no IP header), with the
     * checksum and digest fields zeroed. For HMAC-SHA-256 the key is the shared secret
     * followed by the IP source address. The received buffer is not modified.
     *
     * @param eigrpStart Pointer to the start of the EIGRP header.
     * @param size       Total length of the EIGRP packet in bytes.
     * @param authOpt    Pointer to the parsed auth TLV option, or @c nullptr
     *                   if no auth TLV was present.
     * @param source     IP source address of the received packet.
     * @return @c true if authentication passes (or is not required),
     *         @c false if validation fails.
     */
    bool validateAuth(const uint8_t* eigrpStart, size_t size, const packet::TLV16Option* authOpt, const types::IPAddress& source);

    /**
     * @brief Computes the digest of an outgoing EIGRP packet and writes it into its auth TLV.
     *
     * Call once the packet is complete (sequence, ack, flags and TLVs final) and before
     * the checksum is calculated. For MD5 this also stamps the current send key id.
     *
     * @param eigrpStart Pointer to the start of the EIGRP header.
     * @param size       Total length of the EIGRP packet in bytes.
     * @param source     IP source address the packet will be sent with.
     * @return @c true on success or when authentication is off, @c false if the packet
     *         must not be sent (no auth TLV, or no usable key).
     */
    bool signPacket(uint8_t* eigrpStart, size_t size, const types::IPAddress& source);

private:
    config::EigrpInterfaceRegistry& configs; ///< Interface EIGRP configuration registry.
    security::authentication::KeyChainManager& keyMgr; ///< Key-chain manager for key retrieval.
};
} // namespace routing::eigrp

#endif // EIGRP_AUTH_HANDLER_H

