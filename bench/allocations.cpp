// Separate binary to keep instrumentation off the benchmark's timed path.
#include "Replay.hpp"
#include <cstdlib>
#include <iostream>
#include <new>

static std::size_t calls, bytes;
void* operator new(std::size_t n) {
    ++calls;
    bytes += n;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc{};
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

int main() {
    auto events = generateEvents(1000000, 42, 128);
    MatchingEngine engine;
    struct Stats { std::size_t count{}, allocations{}, requested{}; };
    Stats byType[3]{};
    for (auto& e : events) {
        auto& stats = byType[static_cast<int>(e.eventType)];
        auto before = calls, size = bytes;
        auto result = engine.processEvent(e);
        if (!result.accepted) return 1;
        ++stats.count;
        stats.allocations += calls - before;
        stats.requested += bytes - size;
    }
    std::cout << "type,events,new_calls,requested_bytes\n";
    int i = 0;
    for (auto label : {"add", "cancel", "modify"}) {
        auto s = byType[i++];
        std::cout << label << ',' << s.count << ',' << s.allocations << ',' << s.requested << '\n';
    }
}
