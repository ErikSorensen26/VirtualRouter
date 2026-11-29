// ArpShow.cpp

#include "registry/show/stats/arp/ArpShow.h"

#include <algorithm>
#include <chrono>

namespace show::arp
{
types::IPv4Address Entry::arp_address() const { return entry->address(); }

int32_t Entry::arp_age_min() const
{
    // A static or unresolved entry never recorded a MAC, so it has no age to report.
    const std::chrono::steady_clock::time_point learned = entry->learnedAt();
    if (learned == std::chrono::steady_clock::time_point{}) return -1;
    const auto age = std::chrono::steady_clock::now() - learned;
    return static_cast<int32_t>(std::max<int64_t>(0, std::chrono::duration_cast<std::chrono::minutes>(age).count()));
}

types::Mac Entry::arp_hardware_addr() const { return entry->mac(); }

bool Entry::arp_incomplete() const { return entry->state() != infrastructure::Arp::ArpCacheStatus::COMPLETE; }

interface::InterfaceKey Entry::arp_interface() const { return entry->interface(); }
}
