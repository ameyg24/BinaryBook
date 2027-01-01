#include "EventRing.hpp"
#include "Replay.hpp"
#include "Summary.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

// Control for the original one-at-a-time SPSC benchmark.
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
    std::size_t full{}, releases{};
    std::int64_t p50{}, p99{}, p999{}, maximum{};
};

template<class Queue, bool InPlace = false, bool Profile = false>
Trial run(const Events& events, std::size_t limit = 1, std::size_t maxPending = capacity) {
    Queue queue;
    MatchingEngine engine;
    Trial trial;
    EventResult result{};
    std::atomic<bool> finished{}, abort{};
    // Separate pass only. Each producer timestamp is published by the same
    // release/acquire edge as its event and is never overwritten.
    std::vector<Clock::time_point> starts(Profile ? events.size() : 0);
    std::vector<std::int64_t> samples(Profile ? events.size() : 0);
    const auto begin = Clock::now();
    std::thread producer([&] {
        std::size_t retries = 0;
        auto push = [&](const Event& event) {
            if constexpr (InPlace) return queue.tryPushBelow(event, maxPending);
            else return queue.tryPush(event);
        };
        for (const auto& event : events) {
            if constexpr (Profile) starts[event.sequenceNumber - 1] = Clock::now();
            while (!push(event)) {
                if constexpr (Profile) ++retries;
                if (abort.load(std::memory_order_acquire)) return;
                std::this_thread::yield();
            }
        }
        if constexpr (Profile) trial.full = retries;
        finished.store(true, std::memory_order_release);
    });
    try {
        std::size_t next = 0;
        auto match = [&](const Event& event) {
            engine.processEventInto(event, result);
            trial.summary.consume(result);
            if constexpr (Profile) {
                const auto end = Clock::now();
                if (next >= samples.size() || event.sequenceNumber != next + 1)
                    throw std::runtime_error("out-of-order pipeline event");
                samples[next] = std::chrono::duration_cast<std::chrono::nanoseconds>(
                    end - starts[next]).count();
                ++next;
            }
        };
        // Keep the original single-event control's reusable scratch space.
        Event copied{};
        auto consume = [&] {
            if constexpr (InPlace) {
                return queue.consumeUpTo(limit, match) != 0;
            } else {
                if (!queue.tryPop(copied)) return false;
                match(copied);
                return true;
            }
        };
        for (;;) {
            if (consume()) {
                if constexpr (Profile) ++trial.releases;
                continue;
            }
            if (!finished.load(std::memory_order_acquire)) {
                std::this_thread::yield();
                continue;
            }
            // A final push could have raced with our first empty check.
            if (!consume()) break;
            if constexpr (Profile) ++trial.releases;
        }
        if constexpr (Profile)
            if (next != samples.size()) throw std::runtime_error("incomplete pipeline");
    } catch (...) {
        abort.store(true, std::memory_order_release);
        producer.join();
        throw;
    }
    producer.join();
    trial.ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-begin).count();
    trial.book = engine.book().snapshot();
    if constexpr (Profile) {
        std::sort(samples.begin(), samples.end());
        auto percentile = [&](std::size_t k) { return samples[(samples.size() * k - 1) / 1000]; };
        trial.p50 = percentile(500);
        trial.p99 = percentile(990);
        trial.p999 = percentile(999);
        trial.maximum = samples.back();
    }
    return trial;
}

std::size_t parseLimit(std::string_view arg) {
    std::size_t value{};
    const char* last = arg.data() + arg.size();
    const auto [end, error] = std::from_chars(arg.data(), last, value);
    if (error != std::errc{} || end != last || !value || value > capacity)
        throw std::invalid_argument("expected a limit between 1 and 1024");
    return value;
}

int main(int argc, char** argv) try {
    const bool comparePending = argc == 6 && std::string_view(argv[4]) == "--max-pending";
    const bool drain = (argc == 4 || comparePending) && std::string_view(argv[2]) == "--drain";
    if (argc > 2 && !drain)
        throw std::invalid_argument("usage: book_pipeline [events [--drain limit [--max-pending n]]]");
    const auto limit = drain ? parseLimit(argv[3]) : 1;
    const auto maxPending = comparePending ? parseLimit(argv[5]) : capacity;
    const auto n = argc > 1 ? std::stoull(argv[1]) : 1000000;
    const auto events = generateEvents(n, 42, 128);
    verifyReplay(events, n <= 20000);
    MatchingEngine reference;
    Summary expected;
    for (const auto& event : events) expected.consume(reference.processEvent(event));
    const auto book = reference.book().snapshot();
    auto verify = [&](const Trial& t) {
        if (t.summary != expected || t.book != book || t.summary.accepted != n)
            throw std::runtime_error("pipeline diverged from sequential replay");
    };
    std::cout << "run,queue,capacity,events,accepted,trades,shares,result_digest,elapsed_ns";
    if (drain) {
        std::cout << ",limit,combined_digest," << (comparePending ? "push_retries" : "full_retries")
                  << ",releases,p50_ns,p99_ns,p999_ns";
        if (comparePending) std::cout << ",max_pending,profile_elapsed_ns,max_ns";
    }
    std::cout << '\n';
    for (int i = 1; i <= (drain ? 6 : 5); ++i) {
        for (int j = 0; j < 2; ++j) {
            // In the admission comparison both arms use the same in-place
            // consumer and producer code. Only the runtime bound differs.
            const bool control = (i + j) % 2 == 0;
            const bool single = control && !comparePending;
            const auto pending = control ? capacity : maxPending;
            const char* name = comparePending ? (control ? "drain" : "bounded")
                                              : single ? "spsc" : (drain ? "drain" : "mutex");
            auto t = single ? run<EventRing<capacity>>(events)
                            : drain ? run<EventRing<capacity>, true>(events, limit, pending)
                                    : run<MutexRing<capacity>>(events);
            verify(t);
            std::cout << i << ',' << name << ',' << capacity << ',' << n
                      << ',' << t.summary.accepted << ',' << t.summary.trades << ',' << t.summary.volume
                      << ',' << t.summary.digest << ',' << t.ns;
            if (drain) {
                auto profile = single ? run<EventRing<capacity>, false, true>(events)
                                      : run<EventRing<capacity>, true, true>(events, limit, pending);
                verify(profile);
                for (const auto& order : t.book) {
                    t.summary.mix(order.id); t.summary.mix(int(order.side));
                    t.summary.mix(order.price); t.summary.mix(order.remaining);
                }
                std::cout << ',' << (single ? 1 : limit) << ',' << t.summary.digest
                          << ',' << profile.full << ',' << profile.releases
                          << ',' << profile.p50 << ',' << profile.p99 << ',' << profile.p999;
                if (comparePending)
                    std::cout << ',' << pending << ',' << profile.ns << ',' << profile.maximum;
            }
            std::cout << '\n';
        }
    }
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
