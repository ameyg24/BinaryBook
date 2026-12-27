// Separate binary to keep instrumentation off the benchmark's timed path.
#include "Replay.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
#include <string_view>

static std::size_t calls, bytes;
void* operator new(std::size_t n) {
    ++calls;
    bytes += n;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc{};
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

// Open a single price level and grow the ID table before counting. The
// next 2,047 orders fit the same table, so we can isolate FIFO node requests.
static int measureQueue() {
    constexpr int setup = 2049, total = 4096, price = 15000;
    std::cout << "run,setup,measured,new_calls,requested_bytes,trades\n";
    for (int run = 1; run <= 4; ++run) {
        OrderBook book;
        auto post = [&](int id) {
            auto result = book.matchOrder({id, Side::Buy, OrderType::Limit, price, 1});
            return result.accepted && result.trades.empty();
        };
        for (int id = 1; id <= setup; ++id)
            if (!post(id)) return 1;

        const auto startCalls = calls, startBytes = bytes;
        for (int id = setup + 1; id <= total; ++id)
            if (!post(id)) return 1;
        const auto requests = calls - startCalls, requested = bytes - startBytes;

        auto sweep = book.matchOrder({total + 1, Side::Sell, OrderType::Market, 0, total});
        if (!sweep.accepted || sweep.trades.size() != total || book.getOrderCount() ||
            book.getBestBid() || book.getBestAsk()) return 1;
        for (int id = 1; id <= total; ++id)
            if (sweep.trades[id - 1] != Trade{id, total + 1, price, 1}) return 1;
        std::cout << run << ',' << setup << ',' << total - setup << ',' << requests
                  << ',' << requested << ',' << sweep.trades.size() << '\n';
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--fifo") return measureQueue();
    const bool reuse = argc == 2 && std::string_view(argv[1]) == "--reuse";
    const bool primed = argc == 2 && std::string_view(argv[1]) == "--primed";
    if (argc > 1 && !reuse && !primed) return 2;
    auto events = generateEvents(1000000, 42, 128);
    MatchingEngine engine;
    EventResult result{};
    std::uint64_t prefix = 0;
    if (primed) {
        // Populate both level caches and the output vector, then start empty.
        // The prefix is reported separately from the 1M measured events.
        auto before = calls, size = bytes;
        std::uint64_t seq = 0;
        for (Side side : {Side::Buy, Side::Sell}) {
            for (int i = 1; i <= 128; ++i) {
                engine.processEventInto({++seq, EventType::Add, i, side, OrderType::Limit, i, 1}, result);
                if (!result.accepted || !result.trades.empty()) return 1;
            }
            Side opposite = side == Side::Buy ? Side::Sell : Side::Buy;
            engine.processEventInto({++seq, EventType::Add, 129, opposite, OrderType::Market, 0, 128}, result);
            if (result.trades.size() != 128 || engine.book().getOrderCount()) return 1;
        }
        auto setupCalls = calls - before, setupBytes = bytes - size;
        std::cerr << "prefix=" << seq << " new_calls=" << setupCalls
                  << " requested_bytes=" << setupBytes << '\n';
        prefix = seq;
        for (auto& e : events) e.sequenceNumber += prefix;
    }
    struct Stats { std::size_t count{}, allocations{}, requested{}; };
    Stats byType[3]{};
    MatchingEngine control;
    for (auto& e : events) {
        auto& stats = byType[static_cast<int>(e.eventType)];
        auto before = calls, size = bytes;
        if (reuse || primed) engine.processEventInto(e, result);
        else result = engine.processEvent(e);
        if (!result.accepted) return 1;
        ++stats.count;
        stats.allocations += calls - before;
        stats.requested += bytes - size;
        if (primed) {
            auto original = e;
            original.sequenceNumber -= prefix;
            auto expected = control.processEvent(original);
            if (result.accepted != expected.accepted || result.trades != expected.trades) return 1;
        }
    }
    if (primed && control.book().snapshot() != engine.book().snapshot()) return 1;
    std::cout << "type,events,new_calls,requested_bytes\n";
    int i = 0;
    for (auto label : {"add", "cancel", "modify"}) {
        auto s = byType[i++];
        std::cout << label << ',' << s.count << ',' << s.allocations << ',' << s.requested << '\n';
    }
}
