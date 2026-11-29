// EigrpPacketBuilder.cpp

#include "EigrpPacketBuilder.h"
#include "eigrp/core/Eigrp.h"
#include "processing/PacketBuilder.hpp"
#include "eigrp/EigrpTypes.h"
#include "eigrp/interface/AuthHandler.h"
#include "eigrp/interface/EigrpInterface.h"
#include "eigrp/topology/TopologyTable.h"
#include "TLVBuilder.h"
#include "Neighbor.h"
#include "registry/config/router/EigrpRegistry.h"

namespace routing::eigrp
{
std::optional<packet::EigrpHeader> EigrpPacketBuilder::buildHeader(processing::PacketBuilder& packet,
    uint8_t opcode, uint32_t seq, uint32_t ack, uint16_t virId, uint32_t asn
)
{
    packet::EigrpHeader e = packet.reserveAndBuildHeader<packet::EigrpHeader>(packet::HeaderType::EIGRP);
    if (!e.buffer) return std::nullopt;

    e.setVersion(2);
    e.setOpcode(opcode);
    e.setSequence(seq);
    e.setAck(ack);
    e.setVirtualRouterId(virId);
    e.setAutonomousSystem(asn);
    e.setFlagInit(false);
    e.setFlagCondRecv(false);
    e.setFlagRestart(false);
    e.setFlagEndOfTable(false);
    return e;
}

void EigrpPacketBuilder::appendAuthTLV(packet::TLV16BufferManager& tlv, EigrpInterface& iface)
{
    if (!iface.isAuthEnabled()) return;
    auto* buf = tlv.getNextValBuf(52); // max: SHA256 (20 + 32)
    if (!buf) return;
    uint16_t valSize = iface.auth.buildAuthTLV(buf);
    if (valSize == 0) return;
    tlv.append(EIGRP_OPTION_AUTHENTICATION, static_cast<uint16_t>(valSize + 4), nullptr, valSize);
}

bool EigrpPacketBuilder::appendStubTLV(packet::TLV16BufferManager& tlv, const config::EigrpRegistry& configs)
{
    auto stub = configs.get<&config::EigrpRegistry::STUB>();
    if (!stub.hasValue() || stub.load().none()) return false;
    TLVBuilder::encodeStubOption(tlv.getNextValBuf(), getStubConfig(configs));
    tlv.append(EIGRP_OPTION_STUB, 6, nullptr, 2);
    return true;
}

size_t EigrpPacketBuilder::appendRoutes(EigrpInterface& iface, packet::TLV16BufferManager& tlv, const std::vector<const RouteInfo*>& routes, uint64_t bw, uint64_t delay, TLVType tlvVersion)
{
    size_t appended = 0;
    for (auto* r : routes)
    {
        auto* buf = tlv.getNextValBuf();
        if (!buf) break;

        TLVBuilder::RouteType type = r->routeInfo.routeType == RouteType::EXTERNAL
            ? static_cast<TLVBuilder::RouteType>(static_cast<uint16_t>(tlvVersion) | 3)
            : static_cast<TLVBuilder::RouteType>(static_cast<uint16_t>(tlvVersion) | 2);
        uint16_t len = TLVBuilder::encodeRouteOption(iface, buf, tlv.maxSize(), r, bw, delay, type);
        if (len == 0) break;

        if (tlv.append(static_cast<uint16_t>(type), len + 4, nullptr, len))
            appended++;
        else break;
    }
    return appended;
}

bool EigrpPacketBuilder::appendParameterTLV(packet::TLV16BufferManager& tlv, EigrpInterface& iface)
{
    uint8_t* val = tlv.getNextValBuf(8);
    if (!val) return false;
    if (iface.rtp.pendingPeerTermination.load(std::memory_order_relaxed))
    {
        std::memset(val, 0, 6);
        utils::write<uint16_t>(val + 6, iface.configs.get<&config::EigrpInterfaceRegistry::HOLD_TIME>().load());
        iface.rtp.pendingPeerTermination.store(false, std::memory_order_release);
    }
    else
    {
        KValue k = getKValues(iface.getConfigs());
        TLVBuilder::calculateParameters(val, k, iface.configs.get<&config::EigrpInterfaceRegistry::HOLD_TIME>().load());
    }
    return tlv.append(EIGRP_OPTION_PARAMETER, 12, nullptr, 8);
}

bool EigrpPacketBuilder::appendVersionTLV(packet::TLV16BufferManager& tlv)
{
    uint8_t* val = tlv.getNextValBuf(4);
    if (!val) return false;
    utils::write<uint16_t>(val, EIGRP_VERSION_RELEASE);
    utils::write<uint16_t>(val + 2, EIGRP_VERSION_TLS);
    return tlv.append(EIGRP_OPTION_VERSION, 8, nullptr, 4);
}

size_t EigrpPacketBuilder::appendSequenceTLVs(packet::TLV16BufferManager& tlv, const std::vector<types::IPAddress>& neighbors)
{
    if (neighbors.empty()) return 0;

    const uint8_t ipSize = static_cast<uint8_t>(neighbors.front().isIPv6() ? 16 : 4);
    size_t maxFit = (tlv.maxSize() - tlv.size() - 13) / ipSize;
    size_t amount = std::min(maxFit, neighbors.size());
    if (amount == 0) return 0;

    uint16_t payloadLength = static_cast<uint16_t>((amount * ipSize) + 1);
    uint16_t tlvLength = payloadLength + 4;

    auto* buf = tlv.getNextValBuf(payloadLength);
    if (!buf) return 0;

    buf[0] = ipSize;

    size_t offset = 1;
    for (size_t i = 0; i < amount; i++)
    {
        const auto& ip = neighbors[i];
        if (ip.isIPv4()) {
            utils::write<uint32_t>(buf + offset, ip.v4());
        } else {
            utils::write<__uint128_t>(buf + offset, ip.v6());
        }
        offset += ipSize;
    }
    
    tlv.append(EIGRP_OPTION_SEQUENCE, tlvLength, nullptr, payloadLength);
    return amount;
}

bool EigrpPacketBuilder::appendMulticastSeqTLV(packet::TLV16BufferManager& tlv, uint32_t seq)
{
    uint8_t* val = tlv.getNextValBuf(4);
    if (!val) return false;
    utils::write<uint32_t>(val, seq);
    return tlv.append(EIGRP_OPTION_MULTICAST_SEQUENCE, 8, nullptr, 4);
}
} // namespace routing::eigrp
