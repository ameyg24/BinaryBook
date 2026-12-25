#pragma once
#include <cstdint>
#include <vector>
#include "Trade.hpp"
#include "OrderBook.hpp"
#include "Event.hpp"
struct EventResult {
    std::uint64_t sequenceNumber_;
    bool accepted_;
    std::vector<Trade> trades;
};

class MatchingEngine {
private:
    OrderBook orderBook_;
public:
    EventResult processEvent(const Event& event);
};