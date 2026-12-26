#include "Replay.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>

using Clock = std::chrono::steady_clock;
using Ns = std::chrono::nanoseconds;
using Events = std::vector<Event>;
struct Summary {
    std::uint64_t accepted{}, trades{}, volume{}, digest{14695981039346656037ULL};
    void mix(std::uint64_t x) { digest = (digest ^ x) * 1099511628211ULL; }
    void consume(const EventResult& r) {
        accepted += r.accepted;
        trades += r.trades.size();
        mix(r.sequenceNumber);
        mix(r.accepted);
        mix(r.trades.size());
        for (auto& t : r.trades) {
            volume += t.quantity;
            mix(t.buyerOrderId); mix(t.sellerOrderId); mix(t.priceCents); mix(t.quantity);
        }
    }
    bool operator==(const Summary&) const = default;
};

template<bool timed>
Summary run(const Events& events, std::size_t count, std::vector<std::int64_t>& samples,
            std::int64_t& elapsed) {
    MatchingEngine engine;
    Summary sum;
    auto begin = Clock::now();
    for (std::size_t i = 0; i < count; ++i) {
        Clock::time_point t;
        if constexpr (timed) t = Clock::now();
        auto result = engine.processEvent(events[i]);
        if constexpr (timed) samples[i] = std::chrono::duration_cast<Ns>(Clock::now()-t).count();
        sum.consume(result);
    }
    elapsed = std::chrono::duration_cast<Ns>(Clock::now()-begin).count();
    for (auto& o : engine.book().snapshot()) {
        sum.mix(o.id); sum.mix(int(o.side)); sum.mix(o.price); sum.mix(o.remaining);
    }
    return sum;
}

int main(int argc, char** argv) try {
    const std::size_t n = argc > 1 ? std::stoull(argv[1]) : 1000000;
    const int repeats = argc > 2 ? std::stoi(argv[2]) : 3;
    const unsigned seed = argc > 3 ? std::stoul(argv[3]) : 42;
    const std::size_t depth = argc > 4 ? std::stoull(argv[4]) : 128;
    if (repeats < 0 || repeats > 100 || depth > 10000) throw std::invalid_argument("invalid options");
    const auto events = generateEvents(n, seed, depth);
    verifyReplay(events, n <= 20000);
    std::size_t limits=0, markets=0, cancels=0, modifies=0;
    for (auto& e : events) {
        limits += e.orderType == OrderType::Limit;
        markets += e.orderType == OrderType::Market;
        cancels += e.eventType == EventType::Cancel;
        modifies += e.eventType == EventType::Modify;
    }
    std::cerr << "verified=" << n << " seed=" << seed << " depth=" << depth
              << " limit=" << limits << " market=" << markets << " cancel=" << cancels
              << " modify=" << modifies << '\n';
    if (!repeats) return 0;
    std::vector<std::int64_t> samples(n);
    std::int64_t elapsed;
    run<false>(events, std::min<std::size_t>(100000, n), samples, elapsed);
    std::cout << "run,events,seed,depth,limit,market,cancel,modify,accepted,trades,shares,digest,elapsed_ns,p50_ns,p99_ns,p999_ns\n";
    Summary first;
    for (int r = 1; r <= repeats; ++r) {
        auto sum = run<false>(events, n, samples, elapsed);
        if (r == 1) first = sum;
        std::int64_t ignored;
        if (sum != first || run<true>(events, n, samples, ignored) != first)
            throw std::runtime_error("inconsistent replay");
        std::sort(samples.begin(), samples.end());
        auto pct = [&](int perThousand) { return samples[(n*perThousand-1)/1000]; };
        std::cout << r << ',' << n << ',' << seed << ',' << depth << ',' << limits << ',' << markets
                  << ',' << cancels << ',' << modifies << ',' << sum.accepted << ',' << sum.trades
                  << ',' << sum.volume << ',' << sum.digest << ',' << elapsed << ',' << pct(500)
                  << ',' << pct(990) << ',' << pct(999) << std::endl;
    }
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
