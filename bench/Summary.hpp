#pragma once
#include "MatchingEngine.hpp"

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
