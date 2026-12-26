#pragma once
#include "Event.hpp"
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>

// Exactly one producer and one consumer. Each owns its cursor and caches
// the last observed peer cursor. Only a full/empty boundary needs a refresh.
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

public:
    bool tryPush(const Event& event) noexcept {
        const auto tail = writer_.index.load(std::memory_order_relaxed);
        if (tail - writer_.peer == Capacity) {
            writer_.peer = reader_.index.load(std::memory_order_acquire);
            if (tail - writer_.peer == Capacity) return false;
        }
        events_[tail & (Capacity - 1)] = event;
        // Publish only after all fields in this slot have been written.
        writer_.index.store(tail + 1, std::memory_order_release);
        return true;
    }

    bool tryPop(Event& event) noexcept {
        const auto head = reader_.index.load(std::memory_order_relaxed);
        if (head == reader_.peer) {
            reader_.peer = writer_.index.load(std::memory_order_acquire);
            if (head == reader_.peer) return false;
        }
        event = events_[head & (Capacity - 1)];
        // Release the slot for reuse only after copying the entire event.
        reader_.index.store(head + 1, std::memory_order_release);
        return true;
    }
};
