/**
 * @file NullIngress.h
 * @brief In-memory ingress backend with no NIC or socket, for interfaces with no real hardware
 * and for testing.
 */

#ifndef NULL_INGRESS_H
#define NULL_INGRESS_H

#include <condition_variable>
#include <mutex>

#include "IngressBase.h"

namespace hardware::ingress
{

/**
 * @brief Ingress backend that never touches a NIC or socket; delivers no frames.
 * @ingroup HARDWARE_INGRESS
 *
 * `NullIngress` implements the same @ref IngressBase contract as @ref IngressPacket and
 * @ref IngressXdp, but @ref pollFrame() always reports nothing available and
 * @ref waitEvent() blocks on a condition variable rather than a kernel ring or socket. It
 * exists for interfaces that have no backing hardware: @ref hardware::ingress::create()
 * requires a real @c AF_PACKET socket, which fails without `CAP_NET_RAW`. `NullIngress`
 * gives the RX thread a working (if idle) backend without requiring any privilege or NIC,
 * mirroring @ref hardware::egress::NullEgress on the TX side.
 *
 * ## Architectural Role
 * Selected by @ref hardware::ingress::create() only when @ref IngressPacket construction
 * throws (no privilege, missing interface, etc.) -- the same fallback shape
 * @ref hardware::egress::create() already uses for @ref hardware::egress::NullEgress.
 *
 * ## Lifecycle & Ownership
 * Acquires no OS resource. @ref stopRx() wakes any thread blocked in @ref waitEvent().
 *
 * @see IngressBase, IngressPacket, IngressXdp
 */
class NullIngress : public IngressBase
{
public:
    explicit NullIngress(interface::Interface& iface, const qos::ingress::RxQueueOpts& opts);
    ~NullIngress() override = default;

protected:
    /// @brief Always reports no frame available.
    bool pollFrame(FrameView& out) override;

    /// @brief Blocks until @ref stopRx() is called; there is no hardware event to wait on.
    void waitEvent() override;

    /// @brief No-op: there is no kernel ring slot to return.
    void returnToDevice(uint32_t index) override;

    /// @brief Wakes any thread blocked in @ref waitEvent().
    void stopRx() override;

private:
    std::mutex mu;
    std::condition_variable cv;
    bool stopping = false;
};

} // namespace hardware::ingress

#endif // NULL_INGRESS_H
