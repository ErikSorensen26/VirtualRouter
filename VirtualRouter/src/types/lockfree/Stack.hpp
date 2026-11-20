/**
 * @file Stack.hpp
 * @brief Lock-free atomic LIFO stack for concurrent access.
 * @ingroup TYPES
 */

#ifndef TYPES_LOCKFREE_STACK_HPP
#define TYPES_LOCKFREE_STACK_HPP

#include <atomic>
#include <RCU.hpp>

namespace types::lockfree
{

/**
 * @brief Lock-free LIFO stack for single-producer / multi-consumer or
 *        multi-producer / multi-consumer access patterns.
 * @ingroup TYPES
 *
 * Implemented as a Treiber stack: each push and pop is a CAS loop on the
 * `head` pointer, requiring no mutex. Operations are lock-free (some thread
 * always makes progress), not wait-free -- a thread can in principle retry
 * its CAS indefinitely under sustained contention from other threads.
 *
 * ## Architectural Role
 * Intended for lightweight inter-thread queuing of small value types (e.g.,
 * free-list indices, recycled packet slots) where lock overhead would
 * dominate. Not suitable for types with non-trivial destructors that must
 * run in a specific order.
 *
 * ## Lifecycle & Ownership
 * Each pushed value is heap-allocated in an internal `Node`. Popped values
 * transfer ownership back to the caller. The destructor frees any remaining
 * nodes; all concurrent access must have ceased before destruction.
 *
 * ## Memory (RCU)
 * A pop reads the head and its `next` under a `utils::RCU::Guard`, and the
 * popped node is retired through `utils::RCU` rather than deleted, so no node
 * another popper may still be reading is freed. Because a node's address
 * cannot be reused while any guard that saw it is open, the head CAS cannot
 * succeed against a recycled node either (no ABA). The node is retired after
 * the guard is released, since `utils::RCU::retire` can run `synchronize()`.
 *
 * @warning Never call pop while holding a `utils::RCU::Guard`: it retires the popped node.
 *
 * @tparam T Value type to store. Must be copy-constructible. Prefer small
 *           value types to avoid per-push heap allocation overhead.
 */
template<typename T>
class Stack {
private:
    struct Node {
        T data;
        Node* next;
        Node(T d) : data(d), next(nullptr) {}
    };
    std::atomic<Node*> head{nullptr}; ///< Top of the stack; null when empty.

public:
    /// Frees any remaining nodes; concurrent access must have ceased.
    ~Stack()
    {
        Node* n = head.load();
        while (n)
        {
            Node* next = n->next;
            delete n;
            n = next;
        }
    }

    /**
     * @brief Pushes a value onto the top of the stack.
     *
     * Allocates a new node and installs it as the new head via a CAS retry
     * loop. The loop spins until no competing push wins the same head slot.
     *
     * @param val Value to push. Copied into the heap-allocated node.
     */
    void push(T val) {
        Node* newNode = new Node(val);
        newNode->next = head.load(std::memory_order_relaxed);
        // The node is filled before the release that publishes it as the head.
        while (!head.compare_exchange_weak(newNode->next, newNode, std::memory_order_release, std::memory_order_relaxed));
    }

    /**
     * @brief Pops the top value from the stack.
     *
     * Removes the head node via a CAS retry loop under an RCU guard, copies
     * its value into `result`, then retires the node through RCU.
     *
     * @param[out] result Receives the popped value on success.
     * @return True if a value was popped; false if the stack was empty.
     */
    bool pop(T& result) {
        Node* oldHead;
        {
            // Held across the next read and the CAS: the node cannot be freed or reused while it is open.
            utils::RCU::Guard guard;
            oldHead = head.load(std::memory_order_acquire);
            while (oldHead && !head.compare_exchange_weak(oldHead, oldHead->next, std::memory_order_acq_rel, std::memory_order_acquire));
            if (!oldHead) return false;
            result = oldHead->data;
        }
        utils::RCU::retireObject(oldHead);
        return true;
    }
};

} // namespace types::lockfree

#endif // TYPES_LOCKFREE_STACK_HPP

