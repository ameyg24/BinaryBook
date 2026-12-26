#include "EventRing.hpp"
#include "Replay.hpp"
#include "Summary.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

// Same storage, copy, backpressure and retry policy as the SPSC ring.
template<std::size_t Capacity>
class MutexRing {
    std::array<Event, Capacity> events_{};
    std::mutex mutex_;
    std::size_t head_{}, tail_{};
public:
    bool tryPush(const Event& event) {
        std::lock_guard lock(mutex_);
        if (tail_ - head_ == Capacity) return false;
        events_[tail_++ % Capacity] = event;
        return true;
    }
    bool tryPop(Event& event) {
        std::lock_guard lock(mutex_);
        if (head_ == tail_) return false;
        event = events_[head_++ % Capacity];
        return true;
    }
};

using Clock = std::chrono::steady_clock;
constexpr std::size_t capacity = 1024;
using Events = std::vector<Event>;
struct Trial {
    Summary summary;
    std::vector<RestingOrder> book;
    std::int64_t ns{};
};

template<class Queue>
Trial run(const Events& events) {
    Queue queue;
    MatchingEngine engine;
    Trial trial;
    EventResult result{};
    std::atomic<bool> finished{}, abort{};
    const auto begin = Clock::now();
    std::thread producer([&] {
        for (const auto& event : events) {
            while (!queue.tryPush(event)) {
                if (abort.load(std::memory_order_acquire)) return;
                std::this_thread::yield();
            }
        }
        finished.store(true, std::memory_order_release);
    });
    try {
        Event event{};
        for (;;) {
            if (!queue.tryPop(event)) {
                if (!finished.load(std::memory_order_acquire)) {
                    std::this_thread::yield();
                    continue;
                }
                // A final push could have raced with our first empty check.
                if (!queue.tryPop(event)) break;
            }
            engine.processEventInto(event, result);
            trial.summary.consume(result);
        }
    } catch (...) {
        abort.store(true, std::memory_order_release);
        producer.join();
        throw;
    }
    producer.join();
    trial.ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-begin).count();
    trial.book = engine.book().snapshot();
    return trial;
}

int main(int argc, char** argv) try {
    const auto n = argc > 1 ? std::stoull(argv[1]) : 1000000;
    const auto events = generateEvents(n, 42, 128);
    verifyReplay(events, n <= 20000);
    MatchingEngine reference;
    Summary expected;
    for (const auto& event : events) expected.consume(reference.processEvent(event));
    const auto book = reference.book().snapshot();
    std::cout << "run,queue,capacity,events,accepted,trades,shares,result_digest,elapsed_ns\n";
    for (int i = 1; i <= 5; ++i) {
        for (int j = 0; j < 2; ++j) {
            const bool spsc = (i + j) % 2 == 0;
            auto t = spsc ? run<EventRing<capacity>>(events) : run<MutexRing<capacity>>(events);
            if (t.summary != expected || t.book != book || t.summary.accepted != n)
                throw std::runtime_error("pipeline diverged from sequential replay");
            std::cout << i << ',' << (spsc ? "spsc" : "mutex") << ',' << capacity << ',' << n
                      << ',' << t.summary.accepted << ',' << t.summary.trades << ',' << t.summary.volume
                      << ',' << t.summary.digest << ',' << t.ns << '\n';
        }
    }
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
