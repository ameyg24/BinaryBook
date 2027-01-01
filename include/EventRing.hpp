#pragma once
#include "Event.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <utility>

// Exactly one producer and one consumer. Each owns its cursor and caches
// the last observed peer cursor. Refresh at the admission or empty boundary.
template<std::size_t Capacity>
class EventRing {
    static_assert(std::has_single_bit(Capacity));
    static_assert(std::atomic<std::size_t>::is_always_lock_free);
    struct alignas(128) Cursor {
        std::atomic<std::size_t> index{0};
        std::size_t peer{};
    };
    Cursor writer_, reader_;
    std::array<Event, Capacity> events_{};

    // Only the consumer calls this. A cached publication can undercount
    // subsequent pushes, but it never grants access to an unpublished slot.
    std::size_t available(std::size_t head) noexcept {
        if (head == reader_.peer)
            reader_.peer = writer_.index.load(std::memory_order_acquire);
        return reader_.peer - head;
    }

public:
    bool tryPush(const Event& event) noexcept {
        return tryPushBelow(event, Capacity);
    }

    // Producer only. Bound published but unreleased events, including any
    // prefix the consumer is visiting. Zero pauses admission. The producer
    // can change the bound between pushes without resizing or dropping data.
    bool tryPushBelow(const Event& event, std::size_t maxPending) noexcept {
        const auto limit = std::min(maxPending, Capacity);
        const auto tail = writer_.index.load(std::memory_order_relaxed);
        // A cached head can only overestimate occupancy. A newly lowered
        // limit can be smaller than the number of events already pending.
        if (tail - writer_.peer >= limit) {
            writer_.peer = reader_.index.load(std::memory_order_acquire);
            if (tail - writer_.peer >= limit) return false;
        }
        events_[tail & (Capacity - 1)] = event;
        // Publish only after all fields in this slot have been written.
        writer_.index.store(tail + 1, std::memory_order_release);
        return true;
    }

    bool tryPop(Event& event) noexcept {
        const auto head = reader_.index.load(std::memory_order_relaxed);
        if (!available(head)) return false;
        event = events_[head & (Capacity - 1)];
        // Release the slot for reuse only after copying the entire event.
        reader_.index.store(head + 1, std::memory_order_release);
        return true;
    }

    // Visit an available FIFO prefix in place, without waiting for a full batch.
    // The callback must not retain the reference or re-enter the consumer.
    // On an exception, only completed visits are removed. The throwing event
    // stays at the front, and the caller decides whether a retry is safe.
    template<class Visit>
    std::size_t consumeUpTo(std::size_t limit, Visit&& visit) {
        const auto head = reader_.index.load(std::memory_order_relaxed);
        const auto count = std::min(limit, available(head));
        if (!count) return 0;
        std::size_t done = 0;
        try {
            for (; done < count; ++done)
                visit(std::as_const(events_[(head + done) & (Capacity - 1)]));
        } catch (...) {
            reader_.index.store(head + done, std::memory_order_release);
            throw;
        }
        // The producer cannot overwrite any borrowed slot until this release.
        reader_.index.store(head + count, std::memory_order_release);
        return count;
    }
};
