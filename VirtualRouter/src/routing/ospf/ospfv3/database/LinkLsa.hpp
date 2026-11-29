/**
 * @file LinkLsa.hpp
 * @brief OSPFv3 Link LSA body format.
 * @ingroup OSPF_V3_DATABASE
 */

#ifndef LINK_LSA_HPP
#define LINK_LSA_HPP

#include <IPAddress.h>
#include <optional>
#include <ByteUtils.hpp>

#include "ospf/transmission/OspfFletcher.hpp"

namespace routing::ospf
{

/**
 * @brief One IPv6 prefix entry inside a Link-LSA.
 * @ingroup OSPF_V3_DATABASE
 *
 * Represents a single prefix advertised on the link by the originating
 * router. Used by neighbors to derive on-link addressing information.
 *
 * Contains:
 * - Prefix options (OSPFv3 flags)
 * - Variable-length IPv6 prefix
 *
 * Created during parsing and serialized as part of LinkLsa.
 */
struct LinkLsaPrefix
{
    uint8_t options;           ///< OSPFv3 prefix flags.
    types::IPv6Prefix prefix;  ///< IPv6 prefix with explicit length.

    bool operator==(const LinkLsaPrefix& rhs) const noexcept
    {
        return options == rhs.options &&
               prefix == rhs.prefix;
    }
};

/**
 * @brief OSPFv3 Link-LSA body.
 * @ingroup OSPF_V3_DATABASE
 *
 * Encodes per-link information originated by a router:
 * - Link-local IPv6 address
 * - Interface priority (DR election)
 * - Advertised prefixes
 *
 * Acts as the boundary between raw packet buffers and internal state.
 * Does not manage flooding, aging, or LSDB insertion.
 *
 * Parsing and serialization must strictly follow wire format ordering.
 */
struct LinkLsa
{
    uint8_t priority;                     ///< DR election priority.
    uint32_t options;                     ///< 24-bit OSPFv3 options.
    types::IPv6Address localLink;         ///< Link-local IPv6 address.
    std::vector<LinkLsaPrefix> prefixes;  ///< Advertised prefixes.

    /**
     * @brief Parse a Link-LSA body from a buffer.
     *
     * Validates minimum size and walks the prefix list with strict
     * bounds checking. Each prefix length is in bits; the prefix takes whole 32-bit words.
     *
     * @param buf Input buffer.
     * @param len Buffer length.
     * @return Parsed LSA or nullopt on failure.
     */
    static std::optional<LinkLsa> build(const uint8_t* buf, uint16_t len)
    {
        if (len < 24) return std::nullopt;

        LinkLsa lsa;

        lsa.priority = buf[0];
        lsa.options = utils::read<uint32_t, 3>(buf + 1);
        lsa.localLink = types::IPv6Address(buf + 4);

        const uint32_t prefixList = utils::read<uint32_t>(buf + 20);
        size_t off = 24;
        for (uint32_t i = 0; i < prefixList; i++)
        {
            if (off + 4 > len) return std::nullopt;
            LinkLsaPrefix link;
            uint8_t prefixLen = buf[off++];
            link.options = buf[off++];
            off += 2; // Reserved.
            if (prefixLen > 128) return std::nullopt;
            uint8_t prefixBytes = (prefixLen + 31) / 32 * 4;

            if (off + prefixBytes > len) return std::nullopt;
            link.prefix = types::IPv6Prefix(buf + off, prefixLen);
            off += prefixBytes;
            lsa.prefixes.push_back(link);
        }

        return lsa;
    }

    /**
     * @brief Serialize the Link-LSA body into a buffer.
     *
     * Writes fixed fields followed by prefix entries. Caller must provide
     * sufficient space (see size()).
     *
     * @param[out] buf Output buffer.
     * @param len Buffer size.
     * @return True on success, false if buffer too small.
     *
     * @warning No rollback on failure; buffer contents undefined.
     */
    bool buildBody(uint8_t* buf, uint16_t len) const
    {
        if (len < 24) return false;

        buf[0] = priority;
        utils::write<uint32_t, 3>(buf + 1, options);
        utils::write<__uint128_t>(buf + 4, localLink.addr);

        utils::write<uint32_t>(buf + 20, static_cast<uint32_t>(prefixes.size()));
        size_t off = 24;
        for (const auto& link : prefixes)
        {
            if (off + 4 > len) return false;
            buf[off++] = link.prefix.prefixLength;
            buf[off++] = link.options;
            buf[off++] = 0;
            buf[off++] = 0;
            uint8_t prefixBytes = (link.prefix.prefixLength + 31) / 32 * 4;

            if (off + prefixBytes > len) return false;
            utils::write<__uint128_t>(buf + off, link.prefix.addr, prefixBytes);
            off += prefixBytes;
        }

        return true;
    }

    /**
     * @brief Compute serialized size of the LSA body.
     *
     * Includes the fixed header and all prefix entries, each prefix padded to whole 32-bit words.
     *
     * @return Total size in bytes.
     */
    inline uint16_t size() const
    {
        uint16_t len = 24;
        for (const auto& link : prefixes)
        {
            len += 4 + ((link.prefix.prefixLength + 31) / 32 * 4);
        }
        return len;
    }

    /**
     * @brief Append fields to Fletcher checksum.
     *
     * Fields are added in wire order to match serialization.
     *
     * @param[in,out] check Checksum accumulator.
     */
    void appendChecksum(ChecksumFletcher& check) const
    {
        check.add(priority);
        check.addU24(options);
        check.addBytes(localLink.raw(), 16);
        check.addU32(static_cast<uint32_t>(prefixes.size()));
        for (const auto& link : prefixes)
        {
            check.add(link.prefix.prefixLength);
            check.add(link.options);
            check.addU16(0);
            uint8_t prefixBytes = (link.prefix.prefixLength + 31) / 32 * 4;
            check.addBytes(link.prefix.raw(), prefixBytes);
        }
    }

    bool operator==(const LinkLsa& rhs) const noexcept
    {
        return priority == rhs.priority &&
               options == rhs.options &&
               localLink.addr == rhs.localLink.addr &&
               prefixes == rhs.prefixes;
    }
};

} // namespace routing::ospf

#endif // LINK_LSA_HPP
