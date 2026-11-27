// LsdbTable.cpp

#include <algorithm>

#include "LsdbTable.h"
#include "ospf/FlagManager.hpp"

namespace routing::ospf
{
void LsdbTable::reserve(size_t n)
{
    db.reserve(n);
}

size_t LsdbTable::size() const noexcept
{
    return db.size();
}

bool LsdbTable::empty() const noexcept
{
    return db.empty();
}

bool LsdbTable::contains(const LsaKey& key) const
{
    return db.contains(key);
}

LsaRecord* LsdbTable::find(const LsaKey& key)
{
    auto it = db.find(key);
    return (it == db.end()) ? nullptr : it->second;
}

const LsaRecord* LsdbTable::find(const LsaKey& key) const
{
    auto it = db.find(key);
    return (it == db.end()) ? nullptr : it->second;
}

void LsdbTable::unindex(const LsaKey& key)
{
    db.erase(key);
    auto& adv = advDb[key];
    adv.erase(key.linkStateId);
    if (adv.empty()) advDb.erase(key);
    auto& type = typeDb[key.lsaType];
    type.erase(key);
    if (type.empty()) typeDb.erase(key.lsaType);
}

bool LsdbTable::erase(const LsaKey& key)
{
    if (dbStorage.find(key) == dbStorage.end())
        return false;

    unindex(key);
    retireStorage(key);
    reapPending();
    return true;
}

void LsdbTable::clear()
{
    db.clear();
    advDb.clear();
    typeDb.clear();

    for (auto it = dbStorage.begin(); it != dbStorage.end();)
        it = retireAt(it);

    reapPending();
}

void LsdbTable::retireNode(O_LSDB::node_type&& node)
{
    utils::RCU::retireObject(new O_LSDB::node_type(std::move(node)));
}

O_LSDB::iterator LsdbTable::retireAt(O_LSDB::iterator it)
{
    auto next = std::next(it);
    const bool unreferenced = it->second.refCnt.load(std::memory_order_acquire) == 0;
    auto node = dbStorage.extract(it);
    if (unreferenced)
        retireNode(std::move(node));
    else
        pendingRemoval.push_back(std::move(node));
    return next;
}

void LsdbTable::retireStorage(const LsaKey& key)
{
    auto it = dbStorage.find(key);
    if (it != dbStorage.end())
        retireAt(it);
}

void LsdbTable::reapPending()
{
    for (auto it = pendingRemoval.begin(); it != pendingRemoval.end();)
    {
        if (it->mapped().refCnt.load(std::memory_order_acquire) == 0)
        {
            retireNode(std::move(*it));
            it = pendingRemoval.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void LsdbTable::releaseMemory()
{
    clear();
}

LsaRecord& LsdbTable::upsertMeta(const IncomingLsaContext& lsa, LsaRecordFlags flags)
{

    // Single lookup + in-place default construction if missing.
    auto [it, inserted] = dbStorage.try_emplace(lsa.key);
    if (inserted)
    {
        db.emplace(lsa.key, &it->second);
        advDb[lsa.key][lsa.key.linkStateId] = &it->second;
        typeDb[lsa.key.lsaType][lsa.key] = &it->second;
    }

    LsaRecord& rec = it->second;

    // Meta update is allocation free.
    storeHeader(rec.header, lsa.header);
    rec.flags = flags;
    rec.incomingInterface = lsa.incomingInterface;
    rec.incomingNeighbor = lsa.incomingNeighbor;

    auto now = std::chrono::steady_clock::now();

    if (inserted)
        rec.installTime = now;

    rec.lastRefreshTime = now;
    return rec;
}

bool LsdbTable::touchRefresh(const LsaKey& key)
{
    LsaRecord* rec = find(key);
    if (!rec)
        return false;

    rec->lastRefreshTime = std::chrono::steady_clock::now();
    return true;
}

bool LsdbTable::setFlags(const LsaKey& key, LsaRecordFlags flags)
{
    LsaRecord* rec = find(key);
    if (!rec)
        return false;

    rec->flags = flags;
    return true;
}

size_t LsdbTable::getTypeSize(uint32_t type)
{
    auto it = typeDb.find(type);
    if (it == typeDb.end()) return 0;
    return it->second.size();
}

size_t LsdbTable::ageAll(uint16_t deltaAge, uint16_t maxAge, bool eraseExpired)
{
    size_t expired = 0;

    if (!eraseExpired)
    {
        for (auto& kv : dbStorage)
        {
            LsaHeader& h = kv.second.header;
            if (h.age & 0x8000) continue;
            storeAge(h, saturatingAddAge(h.age, deltaAge, maxAge));
            if (h.age >= maxAge)
                ++expired;
        }
        return expired;
    }

    for (auto it = dbStorage.begin(); it != dbStorage.end();)
    {
        LsaHeader& h = it->second.header;
        if (h.age & 0x8000)
        {
            ++it;
            continue;
        }
        storeAge(h, saturatingAddAge(h.age, deltaAge, maxAge));

        if (h.age >= maxAge)
        {
            unindex(it->first);
            it = retireAt(it);
            ++expired;
        }
        else
        {
            ++it;
        }
    }

    reapPending();
    return expired;
}

size_t LsdbTable::purgeExpired(uint16_t maxAge)
{
    return purgeIf([&](const LsaKey&, const LsaRecord& r){
        return r.header.age >= maxAge;
    });
}

bool LsdbTable::runDCIntegrityScan()
{
    bool enabled = true;
    forEach([&](const LsaKey&, const LsaRecord& record) {
        if (!InterfaceFlagManager::getDemandCircuits(record.header.options))
            enabled = false;
    });
    return enabled;
}
} // namespace routing::ospf
