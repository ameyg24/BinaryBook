#include "MatchingEngine.hpp"
#include "OrderBook.hpp"
#include <utility>
EventResult MatchingEngine::processEvent(const Event& event) {
    EventResult event_res{event.sequenceNumber, false, {}};
    // Consume a sequenced rejection, but never skip a gap or reapply a retry.
    if (event.sequenceNumber == 0 || event.sequenceNumber != lastSequence_ + 1) return event_res;
    lastSequence_ = event.sequenceNumber;
    if (!isValidEvent(event)) return event_res;
    switch(event.eventType) {
        case EventType::Add: {
            Order order(event.orderId, *event.side, *event.orderType, *event.priceCents, *event.quantity);
            auto [accepted, trades] = orderBook_.matchOrder(order);
            event_res.accepted = accepted;
            event_res.trades = std::move(trades);
            break;
        }
        case EventType::Cancel: {
            event_res.accepted = orderBook_.cancelOrder(event.orderId);
            break;
        }
        case EventType::Modify: {
            auto [accepted, trades] = orderBook_.modifyOrder(event.orderId, *event.priceCents, *event.quantity);
            event_res.accepted = accepted;
            event_res.trades = std::move(trades);
            break;
        }
    }
    return event_res;
};
