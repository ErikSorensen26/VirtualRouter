// Ospfv2Rx.cpp

#include "PacketDispatcherV2.h"
#include "ospf/OspfProcess.h"
#include "ospf/interface/OspfInterfaceBase.h"
#include "ospf/interface/InterfaceTimers.h"
#include "ospf/neighbor/Neighbor.h"
#include "ospf/area/Area.h"
#include "ospf/FlagManager.hpp"

#include "packet/headers/embedded/ospf/Ospfv2HelloHeader.hpp"
#include "packet/headers/embedded/ospf/Ospfv2DBDHeader.hpp"
#include "packet/headers/embedded/ospf/Ospfv2LSAHeader.hpp"
#include "packet/headers/embedded/ospf/Ospfv2LSRHeader.hpp"

#include "ospf/ospfv2/database/OpaqueLsaV2.hpp"

#include "security/Encryption.hpp"
#include "ospf/transmission/OspfFletcher.hpp"
#include "registry/config/router/OspfRegistry.h"

namespace routing::ospf
{

static bool verifyOspfFletcher(const uint8_t* lsa, uint16_t len)
{
    if (len < 20) return false;
    ChecksumFletcher check;
    check.addBytes(lsa + 2, 14);   // options..seqNum (LSA offset 2..15)
    check.addU16(0);               // checksum field (LSA offset 16..17), treated as zero
    check.addBytes(lsa + 18, len - 18); // length..end of body (LSA offset 18..len-1)
    return check.finalize() == utils::read<uint16_t>(lsa + 16);
}

void PacketDispatcherV2::handleIncoming(const packet::Ospfv2Header& ospfHeader, const uint8_t* neighborIp, bool multicast)
{
    types::IPAddress neigIp(neighborIp, iface.area.process.af);
    uint32_t rid = ospfHeader.getRouterID();

    // Check passive
    if (iface.getPassive())
        return;

    // Validate version
    if (ospfHeader.getVersion() != OSPFV2_VERSION)
        return;

    if (ospfHeader.getAreaID() != iface.getAreaId())
        return;

    // Validate size
    size_t packetSize = packet::Ospfv2Header::fixedSize + ospfHeader.getTrail().size();
    if (ospfHeader.getPacketLen() > packetSize) return;

    auto interfaceAuth = getIfaceGlobalBaseConfigs().get<&config::OspfGlobalInterfaceBaseRegistry::AUTHENTICATION_TYPE>();
    auto authType = interfaceAuth.hasValue() ? interfaceAuth.load()
        : getAreaConfigs().get<&config::OspfAreaRegistry::AUTHENTICATION_TYPE>().load();

    HeaderInfo info(ospfHeader.getTrail().data(), packetSize,
        static_cast<uint16_t>(ospfHeader.getPacketLen() - packet::Ospfv2Header::fixedSize),
        static_cast<uint8_t>(authType), neigIp, rid);
    info.neighbor = getNTable().lookup(rid);

    switch (authType)
    {
        case config::OspfAuthType::CRYPTO:
            if (!processOspfCryptoAuthentication(info, ospfHeader))
                return;
            break; // Break to skip checksum (crypto covers checkum).
        case config::OspfAuthType::SIMPLE:
            if (!processOspfSimpleAuthentication(ospfHeader))
                return;
            // Simple still requires checksum so no break.
        default:
        {
            uint32_t sum = 0;
            auto addRange = [&sum](const uint8_t* p, size_t n) {
                size_t i = 0;
                for (; i + 1 < n; i += 2) sum += (static_cast<uint32_t>(p[i]) << 8) | p[i + 1];
                if (i < n) sum += static_cast<uint32_t>(p[i]) << 8;
            };
            addRange(ospfHeader.buffer, 12); // version..areaID
            sum += 0;                        // checksum field, treated as zero (no-op, kept for clarity)
            addRange(ospfHeader.buffer + 14, 2); // authType
            addRange(ospfHeader.buffer + 24, ospfHeader.getTrail().size()); // full trailing region (body + LLS), past the 8-byte auth field
            while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
            uint16_t checksum = static_cast<uint16_t>(~sum);
            if (checksum != ospfHeader.getChecksum())
                return; // Invalid checksum
        }
    }

    // RFC 2328 §8.2: discard packets sourced by this router itself
    if (ospfHeader.getRouterID() == iface.area.process.getRouterId())
        return;

    // Discard unrecognised packet types (valid range: 1–5)
    if (ospfHeader.getType() < 1 || ospfHeader.getType() > 5)
        return;

    if (ospfHeader.getType() == OSPFV2_TYPE_HELLO)
    {
        if (info.neighbor && info.neighbor->unicast == multicast)
            return;
        processHello(info, !multicast);
    }
    else if (info.neighbor)
    {
        switch (ospfHeader.getType())
        {
            case OSPFV2_TYPE_DATABASE_DESCRIPTION:
                processDBD(info);
                break;
            case OSPFV2_TYPE_LINK_STATE_ACK:
                processLSAck(info);
                break;
            case OSPFV2_TYPE_LINK_STATE_REQUEST:
                processLSRequest(info);
                break;
            case OSPFV2_TYPE_LINK_STATE_UPDATE:
                processLSUpdate(info);
                break;
        }
    }
}

void PacketDispatcherV2::processHello(PacketDispatcher::HeaderInfo& info, bool unicast)
{
    packet::Ospfv2HelloHeader hdr;
    hdr.setBuffer(info.payload);

    info.offset += packet::Ospfv2HelloHeader::fixedSize;
    if (info.offset > info.payloadSize)
        return;

    // Validate timers — if mismatch, tear down an existing neighbor; for unknown neighbors just drop
    if (hdr.getHelloInterval() != getHelloInterval() || hdr.getDeadInterval() != getDeadInterval())
    {
        if (info.neighbor)
            info.neighbor->setState(Neighbor::State::DOWN);
        return;
    }

    auto ntype = iface.getNetworkType();
    bool multiAccess = ntype == config::OspfNetworkType::BROADCAST || ntype == config::OspfNetworkType::NON_BROADCAST;

    if (multiAccess)
    {
        if (hdr.getMask() != static_cast<OspfInterface&>(iface).interfaceAddress.getMask())
        {
            if (info.neighbor)
                info.neighbor->setState(Neighbor::State::DOWN);
            return;
        }
    }

    // Create neighbor if first Hello from this router
    if (!info.neighbor)
    {
        info.neighbor = ntable.createNeighbor(info.rid, info.neighborIp, unicast);
        info.neighbor->setState(Neighbor::State::INIT);
    }
    else if (unicast)
    {
        auto state = info.neighbor->getState();
        if (state == Neighbor::State::DOWN || state == Neighbor::State::ATTEMPT)
            info.neighbor->setState(Neighbor::State::INIT);
    }

    // Validate options — neighbor is guaranteed non-null from here on
    if (info.neighbor->getState() != Neighbor::State::FULL && !processOptions<PolicyV2>(static_cast<uint32_t>(hdr.getOptions()), *info.neighbor))
    {
        info.neighbor->setState(Neighbor::State::DOWN);
        return;
    }

    if (ntype == config::OspfNetworkType::BROADCAST || ntype == config::OspfNetworkType::NON_BROADCAST)
    {
        uint8_t* neighborList = info.payload + packet::Ospfv2HelloHeader::fixedSize;
        size_t listSize = info.payloadSize - packet::Ospfv2HelloHeader::fixedSize;
        if (listSize % 4 != 0) return;
        info.offset += listSize;

        // Find RID
        bool ridFound = false;
        for (size_t i = 0; i < listSize; i += 4)
        {
            if (utils::read<uint32_t>(neighborList + i) == iface.area.process.getRouterId())
            {
                ridFound = true;
                break;
            }
        }

        // Handle two way
        if (ridFound)
        {
            // Bidirectional comminication established
            if (info.neighbor->getState() == Neighbor::State::INIT)
                info.neighbor->setState(Neighbor::State::TWOWAY);
        }
        else if (info.neighbor->getState() > Neighbor::State::INIT)
        {
            // No bidirectional communication established
            info.neighbor->setState(Neighbor::State::INIT);
        }
    }
    else if (info.neighbor->getState() == Neighbor::State::INIT)
    {
        info.neighbor->setState(Neighbor::State::TWOWAY);
    }

    getTmgr().startInactiveTimer(*info.neighbor);

    // Update neighbor variables
    if (info.neighbor->priority.load(std::memory_order_relaxed) != hdr.getPriority())
    {
        info.neighbor->priority.store(hdr.getPriority(), std::memory_order_release);
    }

    if (multiAccess)
    {
        // Read new values from the Hello
        const uint8_t  newPriority = hdr.getPriority();
        const uint32_t newDr       = hdr.getDR();
        const uint32_t newBdr      = hdr.getBDR();

        // Update neighbor-advertised DR/BDR and priority from the Hello
        const uint32_t oldDr = info.neighbor->dr.load(std::memory_order_relaxed);
        const uint32_t oldBdr = info.neighbor->bdr.load(std::memory_order_relaxed);
        info.neighbor->priority.store(newPriority, std::memory_order_relaxed);
        info.neighbor->dr.store(newDr, std::memory_order_relaxed);
        info.neighbor->bdr.store(newBdr, std::memory_order_relaxed);

        uint32_t currentDr = static_cast<OspfInterface*>(&iface)->getDrRid();
        uint32_t currentBdr = static_cast<OspfInterface*>(&iface)->getBdrRid();

        // A neighbor's advertised DR/BDR changing is itself a reason to run
        // the election (RFC 2328 §9.2). Without this, a second router that
        // learned its peer became DR only after the adjacency went FULL
        // stayed DROTHER forever instead of taking the empty BDR role.
        const bool election = (newDr != oldDr) || (newBdr != oldBdr) ||
            (newPriority == 0 &&
            (info.neighbor->routerID == currentBdr ||
             info.neighbor->routerID == currentDr)) ||
            (info.neighbor->getState() == Neighbor::State::TWOWAY &&
            ((currentDr == 0) ||
            (currentBdr == 0)));

        if (election)
            runDrElection();
    }

    if (unicast && AreaFlagManager::getLBitV2(static_cast<uint32_t>(hdr.getOptions())))
        processLLSDataBlock(info);
}

void PacketDispatcherV2::processDBD(PacketDispatcher::HeaderInfo& info)
{
    auto state = info.neighbor->getState();
    if (state < Neighbor::State::EXSTART) return;

    packet::Ospfv2DBDHeader hdr;
    hdr.setBuffer(info.payload);

    info.offset += packet::Ospfv2DBDHeader::fixedSize;
    if (info.offset > info.payloadSize) 
        return;

    // Varify only 20 byte lsa blocks exist
    if ((info.payloadSize - info.offset) % 20 != 0)
        return;

    uint8_t options = hdr.getOptions();
    if (!processOptions<PolicyV2>(options, *info.neighbor))
    {
        info.neighbor->setState(Neighbor::State::DOWN);
        return;
    }

    // Verify MTU
    if (!iface.getMtuIgnore() && info.neighbor->mtu != hdr.getMtu())
    {
        info.neighbor->setState(Neighbor::State::DOWN);
        return;
    }

    bool ack = hdr.getSequence() == info.neighbor->currentSeq.load(std::memory_order_relaxed);
    bool init = hdr.getFlagI();

    if (init)
    {
        // Run INIT
        if (!hdr.getFlagI())
            return;
        if (info.offset != info.payloadSize)
            return;

        if (info.offset != info.payloadSize)
            return;

        Neighbor::Role role = info.neighbor->routerID > iface.area.process.getRouterId()
            ? Neighbor::Role::SLAVE
            : Neighbor::Role::MASTER;
        info.neighbor->setRole(role);

        if (role == Neighbor::Role::SLAVE)
            info.neighbor->currentSeq.store(hdr.getSequence());

        else if (state != Neighbor::State::EXSTART)
            // Move to EXSTART, will send init either acking or setting initial sequence.
            info.neighbor->setState(Neighbor::State::EXSTART);

        if (role == Neighbor::Role::SLAVE) // SLAVE
        {
            // Ack MASTERs init, move to EXCHANGE, and await MASTER.
            sendInitDbd(*info.neighbor);
            info.neighbor->setState(Neighbor::State::EXCHANGE);
        }
        else if (ack) // MASTER and Ack received, move to EXCHANGE.
        {
            info.neighbor->setState(Neighbor::State::EXCHANGE);
        }
    }
    else if (state == Neighbor::State::EXCHANGE)
    {
        // RFC 2328 10.6: the master takes only the reply that acknowledges the DBD in flight, and a slave that sees the
        // master's last sequence number again answers with its last DBD instead of treating it as new.
        if (info.neighbor->getRole() == Neighbor::Role::MASTER)
        {
            if (!ack) return;
        }
        else if (ack)
        {
            onDbdRetransmissionTimer(*info.neighbor);
            return;
        }
        else
        {
            info.neighbor->currentSeq.store(hdr.getSequence());
        }

        // Process DB description.
        auto& rtr = info.neighbor->getRtr();
        while (info.offset < info.payloadSize)
        {
            packet::Ospfv2LSAHeader lsaHdr;
            lsaHdr.setBuffer(info.payload + info.offset);

            info.offset += packet::Ospfv2LSAHeader::fixedSize;
            if (info.offset > info.payloadSize) 
                return;

            LsaKey key(lsaHdr.getType(), lsaHdr.getLsID(), lsaHdr.getAdvRouter());

            LsaHeader lsa = {
                .sequence = lsaHdr.getSeqNumber(),
                .checksum = lsaHdr.getChecksum(),
                .length = lsaHdr.getLen(),
                .age = lsaHdr.getAge()
            };

            if (compareLSASummary(lsa, key))
                rtr.lsrs().add(key, key);
        }

        bool peerHasMore = hdr.getFlagM();

        if (info.neighbor->getRole() == Neighbor::Role::SLAVE || info.neighbor->currentDbd.has_value())
            sendDbd(*info.neighbor);

        if (!peerHasMore && !info.neighbor->currentDbd.has_value())
        {
            // Both sides have fully described their databases.
            info.neighbor->setState(Neighbor::State::LOADING);
        }
    }
    else if (state > Neighbor::State::EXCHANGE && info.neighbor->getRole() == Neighbor::Role::SLAVE && ack)
    {
        // The master repeated its last DBD, so our answer to it was lost.
        onDbdRetransmissionTimer(*info.neighbor);
    }

    if (AreaFlagManager::getLBitV2(options))
        processLLSDataBlock(info);
}

void PacketDispatcherV2::processLSAck(HeaderInfo& info)
{
    // Process ACKs.
    auto& rtr = info.neighbor->getRtr();
    while (info.offset < info.payloadSize)
    {
        packet::Ospfv2LSAHeader lsaHdr;
        lsaHdr.setBuffer(info.payload + info.offset);

        info.offset += packet::Ospfv2LSAHeader::fixedSize;
        if (info.offset > info.payloadSize) 
            return;

        LsaKey key(lsaHdr.getType(), lsaHdr.getLsID(), lsaHdr.getAdvRouter());

        LsaHeader lsa = {
            .sequence = lsaHdr.getSeqNumber(),
            .checksum = lsaHdr.getChecksum(),
            .length = lsaHdr.getLen(),
            .age = lsaHdr.getAge()
        };

        auto record = rtr.lsus().get(key);
        if (!record.has_value()) continue;

        if (record->record->header == lsa)
            rtr.lsus().erase(key);
    }
}

void PacketDispatcherV2::processLSRequest(PacketDispatcher::HeaderInfo& info)
{
    packet::Ospfv2LSRHeader hdr;
    hdr.setBuffer(info.payload);

    // Varify only 12 byte lsa blocks exist
    if ((info.payloadSize - info.offset) % 12 != 0)
        return;

    // Process request
    std::vector<std::pair<FloodInfo, LsaRecordRef>> records;
    auto& lsdb = getLsdb();
    while (info.offset < info.payloadSize)
    {
        packet::Ospfv2LSRHeader lsrHdr;
        lsrHdr.setBuffer(info.payload + info.offset);

        info.offset += packet::Ospfv2LSRHeader::fixedSize;
        if (info.offset > info.payloadSize) 
            return;

        LsaKey key(static_cast<uint16_t>(lsrHdr.getType()), lsrHdr.getLsID(), lsrHdr.getAdvRouter());
        if (const LsaRecord* record = lsdb.find(key); record)
        {
            if (key.lsaType < OSPFV2_LSA_OPAQUE_LINK || getOpacheEnabled())
                records.push_back({{FloodReason::UPDATE}, {key, *record}});
        }
    }

    sendReliableLsu(info.neighbor, records);
}

void PacketDispatcherV2::processLSUpdate(PacketDispatcher::HeaderInfo& info)
{
    if (info.payloadSize < 4)
        return;

    if (info.neighbor->getState() < Neighbor::State::EXCHANGE)
        return;

    uint32_t lsuSize = utils::read<uint32_t>(info.payload);
    uint32_t routerId = iface.area.process.getRouterId();

    info.offset += 4;

    std::vector<LsaRecordRef> acks;

    for (int i = 0; i < static_cast<int>(lsuSize); i++)
    {
        packet::Ospfv2LSAHeader lsaHdr;
        lsaHdr.setBuffer(info.payload + info.offset);

        size_t off = info.offset;

        off += packet::Ospfv2LSAHeader::fixedSize;
        if (off > info.payloadSize) 
            return;

        bool selfOrigin = lsaHdr.getAdvRouter() == routerId;

        LsaKey key = {
            lsaHdr.getType(),
            lsaHdr.getLsID(),
            lsaHdr.getAdvRouter()
        };
        LsaHeader hdr = {
            lsaHdr.getSeqNumber(),
            lsaHdr.getChecksum(),
            lsaHdr.getLen(),
            lsaHdr.getAge(),
                lsaHdr.getOptions()
        };

        if (hdr.length < packet::Ospfv2LSAHeader::fixedSize)
            return;
        if (info.offset + hdr.length > info.payloadSize)
            return;

        // Validate raw wire Fletcher checksum (RFC 2328 §C.4) before parsing body
        bool checksumValid = verifyOspfFletcher(info.payload + info.offset, hdr.length);

        info.offset += hdr.length;

        uint16_t bodyLen = hdr.length - packet::Ospfv2LSAHeader::fixedSize;
        auto body = buildLsaBody(static_cast<uint8_t>(key.lsaType), info.payload + off, bodyLen, key.linkStateId);

        if (!body.has_value()) continue;

        IncomingLsaContext context{
            key,
            hdr,
            checksumValid,
            selfOrigin,
            {},
            iface.interfaceId,
            info.neighbor->routerID
        };

        auto result = processLsa<PolicyV2>(context, body.value());
        if (result.has_value() && checksumValid)
            onRequestedLsaReceived(*info.neighbor, key);
        if (result.has_value() && result->decision.shouldAck)
            acks.push_back({context.key, *result->record});

        // RFC 3623 SS3: Grace-LSA arrival (not the LLS restart bit).
        if (result.has_value() && !selfOrigin && checksumValid &&
            (result->decision.action == InstallAction::INSTALL_NEWER) &&
            key.lsaType == OSPFV2_LSA_OPAQUE_LINK &&
            std::holds_alternative<OpaqueLsaV2>(body.value()))
        {
            const auto& opaque = std::get<OpaqueLsaV2>(body.value());
            if (opaque.opaqueType == GRACE_LSA_OPAQUE_TYPE)
            {
                if (auto tlv = GraceLsaTlv::build(opaque.payload.data(), static_cast<uint16_t>(opaque.payload.size())))
                    handleGraceLsaReceived(key.advertisingRouter, *tlv);
            }
        }
    }

    if (!acks.empty())
        sendLsAck(*info.neighbor, acks);

    completeLoadingIfDone(*info.neighbor);
}

void PacketDispatcherV2::processLLSDataBlock(PacketDispatcher::HeaderInfo& info)
{
    info.offset += info.authSize; // Only structure that needs to include auth size

    if (info.offset != info.payloadSize)
        return;

    uint8_t* llsBase = info.payload + info.payloadSize;

    if (info.packetSize < info.offset + 4)
        return;

    // RFC 5613 SS2.2: the LLS length field is a count of 32-bit words, not bytes.
    uint16_t llsLen = static_cast<uint16_t>(utils::read<uint16_t>(llsBase + 2) * 4);
    if (llsLen < 4 || info.offset + llsLen > info.packetSize)
        return;

    bool authEnabled = info.authType == static_cast<uint8_t>(config::OspfAuthType::CRYPTO) &&
        getAuthKey().has_value() && getAuthKeyId().has_value();

    uint32_t extension{0};
    size_t offset = 4;

    auto parseExtensionTLV = [&](uint16_t size) noexcept
    {
        if (size != 4 || offset + 4 > llsLen) 
            return false;

        extension = utils::read<uint32_t>(llsBase + offset);
        offset += 4;
        return true;
    };

    auto parseAuthTLV = [&](uint16_t size) noexcept
    {
        if (!authEnabled || size != 20 || offset + 20 > llsLen)
            return false;

        const uint32_t seq = utils::read<uint32_t>(llsBase + offset);
        if (info.neighbor->lastAuthSeq.load(std::memory_order_relaxed) > seq)
            return false;

        uint8_t key[16]{};
        utils::write<__uint128_t>(key, getAuthKey().value());

        uint8_t digest[16]{};
        security::authentication::generateHMAC(digest, llsBase, llsLen - 16, key, 16, security::authentication::HmacType::MD5);

        if (std::memcmp(digest, llsBase + llsLen - 16, 16) != 0)
            return false;

        offset += 20;
        return true;
    };

    while (offset + 4 < llsLen)
    {
        uint16_t type = utils::read<uint16_t>(llsBase + offset);
        uint16_t size = utils::read<uint16_t>(llsBase + offset + 2);
        offset += 4;

        switch (type)
        {
            case 0x0001:
                if (!parseExtensionTLV(size))
                    return;
                break;
            case 0x0002:
                if (!parseAuthTLV(size))
                    return;
                break;
            default:
                if (offset + size > llsLen)
                    return;
                offset += size;
                break;
        }
    }

    if (!authEnabled) // Validate Checksum if no auth
    {
        ChecksumFletcher check;
        check.addBytes(llsBase + 2, llsLen - 2);
        if (check.finalize() != utils::read<uint16_t>(llsBase))
            return;
    }

    if (getLlsOption(extension, LlsOptions::RESYNC) && info.neighbor)
        onResyncRequested(*info.neighbor);

    // Trigger DC integrity scan so flood-reduction state stays current
    runDCIntegrityScan();
}

bool PacketDispatcherV2::processOspfSimpleAuthentication(const packet::Ospfv2Header& hdr)
{
    auto secretVal = getIfaceGlobalBaseConfigs().get<&config::OspfGlobalInterfaceBaseRegistry::AUTHENTICATION_KEY>();
    if (!secretVal.hasValue()) return true; // Auth not fully enabled.
    if (hdr.getAuthType() != static_cast<uint16_t>(config::OspfAuthType::SIMPLE))
        return false;
    uint8_t secret[8] = {};
    utils::write<uint64_t>(secret, secretVal.load());
    return std::memcmp(hdr.getAuthentication(), secret, 8) == 0;
}

bool PacketDispatcherV2::processOspfCryptoAuthentication(HeaderInfo& info, const packet::Ospfv2Header& hdr)
{
    auto id = getAuthKeyId();
    auto key = getAuthKey();
    if (!id.has_value() || !key.has_value())
        return true; // Auth not fully enabled
    if (info.packetSize < hdr.getPacketLen() + 16)
        return false; // No size for proper auth.
    if (hdr.getAuthType() != static_cast<uint16_t>(config::OspfAuthType::CRYPTO))
        return false;
    uint8_t* auth = hdr.getAuthentication();
    if (auth[2] != id.value())
        return false;
    if (auth[3] != 16)
        return false;
    if (uint32_t seq = utils::read<uint32_t>(auth + 4); seq > info.neighbor->lastAuthSeq.load(std::memory_order_relaxed))
        info.neighbor->lastAuthSeq.store(seq, std::memory_order_release);
    else return false;
    
    uint8_t authSecret[16];
    utils::write<__uint128_t>(authSecret, key.value());
    uint8_t authDigest[16];
    security::authentication::generateHMAC(authDigest, hdr.buffer, hdr.getPacketLen(), authSecret, 16, security::authentication::HmacType::MD5);
    info.authSize = 16;
    return std::memcmp(authDigest, hdr.buffer + hdr.getPacketLen(), 16) == 0;
}

std::optional<LsaBody> PacketDispatcherV2::buildLsaBody(uint8_t type, const uint8_t* buf, uint16_t len, uint32_t lsId)
{
    switch (type)
    {
        case OSPFV2_LSA_ROUTER:
            return RouterLsaV2::build(buf, len);
        case OSPFV2_LSA_NETWORK:
            return NetworkLsaV2::build(buf, len);
        case OSPFV2_LSA_SUM_NET:
            return SummaryNetworkLsa::build(buf, len);
        case OSPFV2_LSA_SUM_ASBR:
            return SummaryRouterLsa::build(buf, len);
        case OSPFV2_LSA_EXTERNAL:
        case OSPFV2_LSA_NSSA:
            return ExternalLsaV2::build(buf, len);
        case OSPFV2_LSA_OPAQUE_LINK:
        case OSPFV2_LSA_OPAQUE_AREA:
        case OSPFV2_LSA_OPAQUE_AS:
            if (!getOpacheEnabled())
                return std::nullopt;
            return OpaqueLsaV2::build(lsId, buf, len);
        default:
            return std::nullopt;
    }
}

} // namespace routing::ospf
