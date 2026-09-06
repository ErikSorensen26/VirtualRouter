// BaseQueue.cpp

#include <pthread.h>
#include <sched.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "BaseQueue.h"
#include <RCU.hpp>

namespace qos::egress
{

BaseQueue::BaseQueue(EgressBase& egress)
    : out(egress)
{}

BaseQueue::~BaseQueue()
{
    stop();
}

void BaseQueue::enqueue(hardware::PacketSlot* pkt)
{
    if (!tryEnqueue(pkt))
    {
        out.cancel(pkt->index);
        return;
    }

    if (wakeSignal.exchange(1, std::memory_order_release) == 0)
        futex_wake(&wakeSignal, 1);
}

void BaseQueue::start()
{
    // Guard against being called on a queue whose worker thread is already
    // running (e.g. a redundant carrier-up event) — assigning over a joinable
    // std::thread calls std::terminate() with no active exception.
    if (runThread.joinable())
        return;

    running.store(true, std::memory_order_release);
    runThread = std::thread([this] {
        const int cpuId = out.getCpuId();
        if (cpuId >= 0)
        {
            cpu_set_t cpuset;
            CPU_ZERO(&cpuset);
            CPU_SET(cpuId, &cpuset);
            pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &cpuset);
        }
        runLoop();
    });
}

void BaseQueue::stop()
{
    running.store(false, std::memory_order_release);
    wakeSignal.exchange(1, std::memory_order_release);
    futex_wake(&wakeSignal, 1);
    if (runThread.joinable())
        runThread.join();
}

void BaseQueue::runLoop()
{
    utils::RCU::registerThread();

    hardware::PacketSlot* pkt;

    while (running.load(std::memory_order_acquire))
    {
        bool sent = false;
        while ((pkt = tryDequeue()) != nullptr)
        {
            if (out.send(pkt->index, pkt->len))
                sent = true;
            else
                out.cancel(pkt->index);
        }
        if (sent) out.flush();

        sent = false;
        while ((pkt = tryDequeue()) != nullptr)
        {
            if (out.send(pkt->index, pkt->len))
                sent = true;
            else
                out.cancel(pkt->index);
        }
        if (sent) out.flush();

        if (wakeSignal.exchange(0, std::memory_order_acq_rel) != 0)
            continue; // something signalled during/after our drain - go around again

        if (!running.load(std::memory_order_acquire))
            break;

        futex_wait(&wakeSignal, 0);
    }

    bool sent = false;
    while ((pkt = tryDequeue()) != nullptr)
    {
        if (out.send(pkt->index, pkt->len))
            sent = true;
        else
            out.cancel(pkt->index);
    }
    if (sent) out.flush();

    utils::RCU::unregisterThread();
}

void BaseQueue::futex_wait(std::atomic<uint32_t>* addr, uint32_t expected)
{
    int rc;
    do {
        rc = syscall(SYS_futex, addr, FUTEX_WAIT | FUTEX_PRIVATE_FLAG,
                     expected, nullptr, nullptr, 0);
    } while (rc == -1 && errno == EINTR);
}

void BaseQueue::futex_wake(std::atomic<uint32_t>* addr, int count)
{
    syscall(SYS_futex, addr, FUTEX_WAKE | FUTEX_PRIVATE_FLAG,
            count, nullptr, nullptr, 0);
}
} // namespace qos::egress
