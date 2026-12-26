#pragma once
#include <cstdint>
#include <vector>
#include "Trade.hpp"
#include "OrderBook.hpp"
#include "Event.hpp"
struct EventResult {
    std::uint64_t sequenceNumber;
    bool accepted;
    std::vector<Trade> trades;
};

class MatchingEngine {
private:
    OrderBook orderBook_;
    std::uint64_t lastSequence_ = 0;
public:
    const OrderBook& book() const { return orderBook_; }
    std::uint64_t lastSequence() const { return lastSequence_; }
    EventResult processEvent(const Event& event);
};
