/**
 * @file ShmCommon.hpp
 * @brief Shared building blocks for the POSIX shared-memory arenas: process identity, the cross-process grow lock, the mapped-region wrapper and the common arena core.
 * @ingroup MEMORY
 */

/**
 * @defgroup MEMORY Shared Memory Arenas
 * @brief POSIX shared-memory block arenas used to hand fixed-size records between processes.
 */

#ifndef SHM_COMMON_HPP
#define SHM_COMMON_HPP

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <sched.h>
#include <stdexcept>
#include <string>
#include <utility>

#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace memory::shm
{
using BlockIndex = uint32_t;

inline constexpr BlockIndex kNilIndex = 0;

using PackedHead = uint64_t;

inline constexpr PackedHead kEmptyHead =
    (static_cast<PackedHead>(0) << 32) | kNilIndex;

inline BlockIndex headIndex(PackedHead h) noexcept
{
    return static_cast<BlockIndex>(h & 0xFFFFFFFFu);
}

inline uint32_t headGeneration(PackedHead h) noexcept
{
    return static_cast<uint32_t>(h >> 32);
}

inline PackedHead makeHead(BlockIndex idx, uint32_t generation) noexcept
{
    return (static_cast<PackedHead>(generation) << 32) |
           static_cast<PackedHead>(idx);
}
static_assert(std::atomic<PackedHead>::is_always_lock_free,
              "ConcurrentArena's free_head/ready_head CAS loops require a native lock-free 64-bit atomic");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
              "GrowLock and the futex signal word require a native lock-free 32-bit atomic");

inline bool processAlive(pid_t pid) noexcept
{
    if (pid <= 0) return false;
    if (::kill(pid, 0) != 0 && errno == ESRCH) return false;
    char path[32];
    std::snprintf(path, sizeof(path), "/proc/%d/stat", static_cast<int>(pid));
    int fd = ::open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return true;
    char buf[512];
    ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
    ::close(fd);
    if (n <= 0) return true;
    buf[n] = '\0';
    const char* p = std::strrchr(buf, ')');
    return !(p && p[1] == ' ' && (p[2] == 'Z' || p[2] == 'X'));
}

inline uint32_t selfPid() noexcept
{
    static std::atomic<uint32_t> cached{0};
    static const int registered = ::pthread_atfork(nullptr, nullptr, []{ cached.store(0, std::memory_order_relaxed); });
    (void)registered;
    uint32_t p = cached.load(std::memory_order_relaxed);
    if (p == 0)
    {
        p = static_cast<uint32_t>(::getpid());
        cached.store(p, std::memory_order_relaxed);
    }
    return p;
}

class GrowLock
{
public:
    void acquire() noexcept
    {
        uint64_t word = state.load(std::memory_order_acquire);
        unsigned spins = 0;
        while (true)
        {
            uint32_t holder = holderPid(word);
            if (holder == 0)
            {
                uint64_t desired = pack(static_cast<uint32_t>(::getpid()), generation(word) + 1);
                if (state.compare_exchange_weak(word, desired, std::memory_order_acq_rel,
                                                 std::memory_order_acquire))
                {
                    return;
                }
                continue;
            }
            if ((spins++ & 63) == 0 && !processAlive(static_cast<pid_t>(holder)))
            {
                uint64_t desired = pack(static_cast<uint32_t>(::getpid()), generation(word) + 1);
                if (state.compare_exchange_weak(word, desired, std::memory_order_acq_rel,
                                                 std::memory_order_acquire))
                {
                    return;
                }
                continue;
            }
            ::sched_yield();
            word = state.load(std::memory_order_acquire);
        }
    }

    void release() noexcept
    {
        uint64_t word = state.load(std::memory_order_relaxed);
        state.store(pack(0, generation(word) + 1), std::memory_order_release);
    }

    void forceClear() noexcept
    {
        uint64_t word = state.load(std::memory_order_relaxed);
        state.store(pack(0, generation(word) + 1), std::memory_order_release);
    }
private:
    static uint32_t holderPid(uint64_t w) noexcept
    {
        return static_cast<uint32_t>(w & 0xFFFFFFFFu);
    }

    static uint32_t generation(uint64_t w) noexcept
    {
        return static_cast<uint32_t>(w >> 32);
    }

    static uint64_t pack(uint32_t pid, uint32_t gen) noexcept
    {
        return (static_cast<uint64_t>(gen) << 32) | pid;
    }

    std::atomic<uint64_t> state{0};
};

inline void growShmObject(const std::string& name, size_t minSize)
{
    int fd = ::shm_open(name.c_str(), O_RDWR, 0600);
    if (fd < 0)
    {
        throw std::runtime_error("shm_open(grow) failed for '" + name + "': " + std::strerror(errno));
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0)
    {
        int err = errno;
        ::close(fd);
        throw std::runtime_error("fstat failed for '" + name + "': " + std::strerror(err));
    }
    if (static_cast<size_t>(st.st_size) < minSize)
    {
        if (int err = ::posix_fallocate(fd, st.st_size, static_cast<off_t>(minSize) - st.st_size); err != 0)
        {
            ::close(fd);
            throw std::runtime_error("ftruncate(grow) failed for '" + name + "': " + std::strerror(err));
        }
    }
    ::close(fd);
}

class MappedRegion
{
public:
    MappedRegion() = default;

    MappedRegion(const MappedRegion&) = delete;
    MappedRegion& operator=(const MappedRegion&) = delete;

    MappedRegion(MappedRegion&& other) noexcept { *this = std::move(other); }
    MappedRegion& operator=(MappedRegion&& other) noexcept
    {
        if (this != &other)
        {
            unmap();
            base = other.base;
            siz = other.siz;
            other.base = nullptr;
            other.siz = 0;
        }
        return *this;
    }

    ~MappedRegion() { unmap(); }

    static MappedRegion create(const std::string& name, size_t sizeBytes)
    {
        ::shm_unlink(name.c_str());
        int fd = ::shm_open(name.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
        if (fd < 0)
        {
            throw std::runtime_error("shm_open(create) failed for '" + name + "': " + std::strerror(errno));
        }
        if (int err = ::posix_fallocate(fd, 0, static_cast<off_t>(sizeBytes)); err != 0)
        {
            ::close(fd);
            ::shm_unlink(name.c_str());
            throw std::runtime_error("ftruncate failed for '" + name + "': " + std::strerror(err));
        }
        return map(fd, sizeBytes);
    }

    static MappedRegion attach(const std::string& name)
    {
        int fd = ::shm_open(name.c_str(), O_RDWR, 0600);
        if (fd < 0)
        {
            throw std::runtime_error("shm_open(attach) failed for '" + name + "': " + std::strerror(errno));
        }
        struct stat st{};
        if (::fstat(fd, &st) != 0)
        {
            int err = errno;
            ::close(fd);
            throw std::runtime_error("fstat failed for '" + name + "': " + std::strerror(err));
        }
        return map(fd, static_cast<size_t>(st.st_size));
    }

    static void destroy(const std::string& name)
    {
        ::shm_unlink(name.c_str());
    }

    void remapTo(size_t newSize)
    {
        if (newSize <= siz) return;
        void* newAddr = ::mremap(base, siz, newSize, MREMAP_MAYMOVE);
        if (newAddr == MAP_FAILED)
        {
            throw std::runtime_error("mremap failed while growing map");
        }
        base = newAddr;
        siz = newSize;
    }

    void* data() const noexcept { return base; }
    std::size_t size() const noexcept { return siz; }

private:
    static MappedRegion map(int fd, size_t sizeBytes)
    {
        void* addr = ::mmap(nullptr, sizeBytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        int err = errno;
        ::close(fd);
        if (addr == MAP_FAILED)
        {
            throw std::runtime_error("map: mmap failed: " + std::string(std::strerror(err)));
        }
        MappedRegion region;
        region.base = addr;
        region.siz = sizeBytes;
        return region;
    }

    void unmap() noexcept
    {
        if (base != nullptr)
        {
            ::munmap(base, siz);
            base = nullptr;
            siz = 0;
        }
    }

    void* base = nullptr;
    size_t siz = 0;
};

inline size_t alignUp(size_t value, size_t alignment) noexcept
{
    return (value + (alignment - 1)) & ~(alignment - 1);
}

inline void checkRegionFitsIn32BitOffset(uint64_t totalBytes, const char* who)
{
    if (totalBytes > std::numeric_limits<BlockIndex>::max())
    {
        throw std::invalid_argument(
            std::string(who) +
            ": requested arena size exceeds the 4 GiB ceiling imposed by using a "
            "32-bit byte offset as the block handle (see ShmCommon.hpp)"
        );
    }
}

inline size_t checkAlignment(size_t payloadSize, size_t payloadAlignment, const char* who)
{
    if (payloadAlignment == 0 || (payloadAlignment & (payloadAlignment - 1)) != 0 ||
        payloadAlignment > 4096)
    {
        throw std::invalid_argument(std::string(who) + ": alignment must be a power of two <= 4096");
    }
    if (payloadSize == 0 || payloadSize > (size_t{1} << 31))
    {
        throw std::invalid_argument(std::string(who) + ": payloadSize must be in [1, 2 GiB]");
    }
    return payloadAlignment < 8 ? 8 : payloadAlignment;
}

inline uint32_t maxBlocksFor(uint64_t arenaHeaderBytes, uint64_t stride) noexcept
{
    uint64_t room = std::numeric_limits<BlockIndex>::max() - arenaHeaderBytes;
    uint64_t n = room / stride;
    return n > std::numeric_limits<uint32_t>::max() ? std::numeric_limits<uint32_t>::max()
                                                    : static_cast<uint32_t>(n);
}
}

#endif // SHM_COMMON_HPP
