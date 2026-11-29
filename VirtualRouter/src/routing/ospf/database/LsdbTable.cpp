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
    return db.find(key) != db.end();
}

LsdbTable::Iterator LsdbTable::findIt(const LsaKey& key)
{
    return db.find(key);
}

LsdbTable::ConstIterator LsdbTable::findIt(const LsaKey& key) const
{
    return db.find(key);
}

LsaRecord* LsdbTable::find(const LsaKey& key)
{
    auto it = findIt(key);
    return (it == db.end()) ? nullptr : it->second;
}

const LsaRecord* LsdbTable::find(const LsaKey& key) const
{
    auto it = findIt(key);
    return (it == db.end()) ? nullptr : it->second;
}

bool LsdbTable::erase(const LsaKey& key)
{
    if (dbStorage.find(key) == dbStorage.end())
        return false;

    db.erase(key);
    auto& adv = advDb[key];
    adv.erase(key.linkStateId);
    auto& type = typeDb[key.lsaType];
    type.erase(key);
    if (adv.empty()) advDb.erase(key);
    if (type.empty()) typeDb.erase(key.lsaType);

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
    {
        if (it->second.refCnt.load(std::memory_order_acquire) == 0)
        {
            it = dbStorage.erase(it);
        }
        else
        {
            auto node = dbStorage.extract(it++);
            pendingRemoval.push_back(std::move(node));
        }
    }

    reapPending();
}

void LsdbTable::retireStorage(const LsaKey& key)
{
    auto it = dbStorage.find(key);
    if (it == dbStorage.end())
        return;

    if (it->second.refCnt.load(std::memory_order_acquire) == 0)
    {
        dbStorage.erase(it);
    }
    else
    {
        auto node = dbStorage.extract(it);
        pendingRemoval.push_back(std::move(node));
    }
}

void LsdbTable::reapPending()
{
    if (pendingRemoval.empty())
        return;

    pendingRemoval.erase(
        std::remove_if(pendingRemoval.begin(), pendingRemoval.end(),
            [](const O_LSDB::node_type& node) {
                return node.mapped().refCnt.load(std::memory_order_acquire) == 0;
            }),
        pendingRemoval.end());
}

void LsdbTable::releaseMemory()
{
    db.clear();
    advDb.clear();
    typeDb.clear();
    dbStorage.clear();
}

LsaRecord& LsdbTable::upsertMeta(const IncomingLsaContext& lsa, LsaRecordFlags flags)
{

    // Single lookup + in-place default construction if missing.
    auto [it, inserted] = dbStorage.try_emplace(lsa.key);
    if (inserted)
    {
        db[lsa.key] = &it->second;
        advDb[lsa.key][lsa.key.linkStateId] = &it->second;
        typeDb[lsa.key.lsaType][lsa.key] = &it->second;
    }

    LsaRecord& rec = it->second;

    // Meta update is allocation free.
    rec.header = lsa.header;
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
    auto it = db.find(key);
    if (it == db.end())
        return false;

    it->second->lastRefreshTime = std::chrono::steady_clock::now();
    return true;
}

bool LsdbTable::setFlags(const LsaKey& key, LsaRecordFlags flags)
{
    auto it = db.find(key);
    if (it == db.end())
        return false;

    it->second->flags = flags;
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
            h.age = saturatingAddAge(h.age, deltaAge, maxAge);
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
        h.age = saturatingAddAge(h.age, deltaAge, maxAge);

        if (h.age >= maxAge)
        {
            db.erase(it->first);
            auto& adv = advDb[it->first];
            adv.erase(it->first.linkStateId);
            auto& type = typeDb[it->first.lsaType];
            type.erase(it->first);
            if (adv.empty()) advDb.erase(it->first);
            if (type.empty()) typeDb.erase(it->first.lsaType);
            it = dbStorage.erase(it);
            ++expired;
        }
        else
        {
            ++it;
        }
    }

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
