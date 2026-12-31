// Untimed classification for the synthetic inputs in this experiment.
#include "Replay.hpp"
#include "Summary.hpp"
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

void profile(unsigned n, unsigned seed, unsigned depth, int ticks) {
    MatchingEngine engine;
    EventResult result{};
    Summary summary;
    unsigned same = 0, passive = 0, crossing = 0;
    // The generator assigns each add its sequence number as a unique ID.
    std::vector<int> prices(n + 1);
    for (const auto& event : generateEvents(n, seed, depth, ticks)) {
        engine.processEventInto(event, result);
        if (!result.accepted) throw std::logic_error("command rejected");
        summary.consume(result);
        auto& price = prices.at(event.orderId);
        if (event.eventType == EventType::Modify) {
            if (price == *event.priceCents) ++same;
            else if (result.trades.empty()) ++passive;
            else ++crossing;
        }
        if (event.priceCents) price = *event.priceCents;
    }
    for (const auto& order : engine.book().snapshot()) {
        summary.mix(order.id);
        summary.mix(int(order.side));
        summary.mix(order.price);
        summary.mix(order.remaining);
    }
    std::cout << n << ',' << seed << ',' << depth << ',' << ticks << ','
              << same + passive + crossing << ',' << same << ',' << passive << ','
              << crossing << ',' << summary.trades << ',' << summary.digest << '\n';
}

int main(int argc, char** argv) {
    if (argc > 2 || (argc == 2 && std::string_view(argv[1]) != "--short"))
        throw std::invalid_argument("usage: profile [--short]");
    std::cout << "events,seed,depth,ticks,modifications,same_price,passive,crossing,trades,digest\n";
    profile(1000000, 42, 128, 32);
    if (argc == 2) return 0;
    profile(10000000, 42, 128, 32);
    profile(1000000, 917, 1024, 32);
    profile(1000000, 1287, 128, 512);
    profile(1000000, 917, 1024, 4096);
}
