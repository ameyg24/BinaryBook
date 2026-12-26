// Isolate the number of fills per event without branching on the bucket
// inside the timed region. This executable is separate from book_bench.
#include "Replay.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>

using Clock = std::chrono::steady_clock;
using Sample = std::chrono::nanoseconds::rep;
constexpr std::array names{"cancel", "modify", "add_0", "add_1", "add_2", "add_3", "add_4plus"};

int main(int argc, char** argv) try {
    const auto n = argc > 1 ? std::stoull(argv[1]) : 1000000;
    const auto events = generateEvents(n, 42, 128);
    verifyReplay(events, n <= 20000);
    std::vector<std::size_t> fills;
    fills.reserve(n);
    {
        MatchingEngine engine;
        for (const auto& event : events)
            fills.push_back(engine.processEvent(event).trades.size());
    }
    std::vector<Sample> durations(n);
    std::cout << "trial,bucket,events,trades,p50_ns,p99_ns,p999_ns\n";
    for (int trial = 1; trial <= 5; ++trial) {
        MatchingEngine engine;
        for (std::size_t i = 0; i < n; ++i) {
            auto start = Clock::now();
            auto result = engine.processEvent(events[i]);
            durations[i] = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
            if (!result.accepted || result.trades.size() != fills[i])
                throw std::runtime_error("profile diverged from warm-up");
        }
        std::array<std::vector<Sample>, names.size()> buckets;
        std::array<std::size_t, names.size()> trades{};
        for (std::size_t i = 0; i < n; ++i) {
            const auto type = events[i].eventType;
            auto bucket = type == EventType::Cancel ? 0 : type == EventType::Modify ? 1 :
                          2 + std::min<std::size_t>(4, fills[i]);
            buckets[bucket].push_back(durations[i]);
            trades[bucket] += fills[i];
        }
        for (std::size_t i = 0; i < buckets.size(); ++i) {
            auto& b = buckets[i];
            if (b.empty()) continue;
            std::sort(b.begin(), b.end());
            auto pct = [&](std::size_t p) { return b[(b.size()*p-1)/1000]; };
            std::cout << trial << ',' << names[i] << ',' << b.size() << ',' << trades[i]
                      << ',' << pct(500) << ',' << pct(990) << ',' << pct(999) << '\n';
        }
    }
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
