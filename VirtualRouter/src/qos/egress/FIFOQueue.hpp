/**
 * @file FIFOQueue.hpp
 * @brief Lock-free MPSC ring-buffer implementation of BaseQueue.
 * @ingroup QOS_EGRESS
 */

#ifndef FIFO_QUEUE_HPP
#define FIFO_QUEUE_HPP

#include <cstdint>
#include <stdexcept>
#include <atomic>

#include "BaseQueue.h"
#include "hardware/PacketSlot.hpp"

namespace qos::egress
{

/**
 * @brief Default BaseQueue implementation: a bounded, lock-free, multi-producer/single-consumer ring.
 *
 * Uses the same Vyukov sequence-number protocol as ThreadPool/ControlScheduler
 * (`seq == pos` free, `seq == pos + 1` full, `seq == pos + capacity` recycled):
 * producers claim a slot via CAS on `tail`, the single consumer (BaseQueue's
 * runLoop thread) advances `head` with a plain increment since only it ever
 * reads or writes that cursor.
 */
class FIFOQueue : public BaseQueue
{
public:
    /**
     * @brief Constructs the ring with `capacity` slots backed by `egress`.
     * @param capacity Ring size; must be a non-zero power of two.
     * @param egress   Hardware send path this queue drains into.
     * @throws std::runtime_error if `capacity` is zero or not a power of two.
     */
    FIFOQueue(uint32_t capacity, EgressBase& egress)
        : BaseQueue(egress)
        , cap(capacity)
        , mask(capacity - 1)
    {
        if (capacity == 0 || (capacity & (capacity - 1)) != 0)
            throw std::runtime_error("FIFOQueue: capacity must be a non-zero power of 2");

        slots = new Slot[cap];
        for (uint32_t i = 0; i < cap; ++i)
            slots[i].seq.store(i, std::memory_order_relaxed);
    }

    ~FIFOQueue() override
    {
        delete[] slots;
    }

protected:
    // ---- producer side (called from any thread) --------------------------

    bool tryEnqueue(hardware::PacketSlot* pkt) override
    {
        uint32_t pos = tail.load(std::memory_order_relaxed);

        for (;;)
        {
            Slot&    s   = slots[pos & mask];
            uint32_t seq = s.seq.load(std::memory_order_acquire);
            int32_t  diff = static_cast<int32_t>(seq) - static_cast<int32_t>(pos);

            if (diff == 0)
            {
                // Slot is free — try to claim it.
                if (tail.compare_exchange_weak(pos, pos + 1,
                                               std::memory_order_relaxed))
                    break;
            }
            else if (diff < 0)
            {
                return false;
            }
            else
            {
                // seq > pos: tail is stale; reload.
                pos = tail.load(std::memory_order_relaxed);
            }
        }

        // We own slots[pos & mask]; write and publish.
        Slot& s  = slots[pos & mask];
        s.pkt    = pkt;
        s.seq.store(pos + 1, std::memory_order_release);
        return true;
    }

    hardware::PacketSlot* tryDequeue() override
    {
        Slot& s = slots[head & mask];
        if (s.seq.load(std::memory_order_acquire) != head + 1)
            return nullptr; // empty or producer mid-write

        hardware::PacketSlot* pkt = s.pkt;
        // Recycle: seq = head + cap signals this slot is available again.
        s.seq.store(head + cap, std::memory_order_release);
        ++head; // plain increment — only one consumer
        return pkt;
    }

    bool isEmpty() const override
    {
        // Safe to call from the consumer thread only.
        return slots[head & mask].seq.load(std::memory_order_acquire) != head + 1;
    }

private:
    struct alignas(64) Slot
    {
        std::atomic<uint32_t>  seq{0};
        hardware::PacketSlot*  pkt = nullptr;
    };

    const uint32_t cap;
    const uint32_t mask;

    // Producers increment tail via CAS.
    alignas(64) std::atomic<uint32_t> tail{0};

    // Consumer increments head as a plain integer (single-consumer guarantee).
    alignas(64) uint32_t head{0};

    Slot* slots = nullptr;
};

} // namespace qos::egress

#endif // FIFO_QUEUE_HPP
