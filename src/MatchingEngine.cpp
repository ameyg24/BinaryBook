#include "MatchingEngine.hpp"

EventResult MatchingEngine::processEvent(const Event& event) {
    EventResult result{};
    processEventInto(event, result);
    return result;
}

void MatchingEngine::processEventInto(const Event& event, EventResult& result) {
    result.sequenceNumber = event.sequenceNumber;
    result.accepted = false;
    result.trades.clear();
    if (event.sequenceNumber == 0 || event.sequenceNumber != lastSequence_ + 1) return;
    lastSequence_ = event.sequenceNumber;
    if (!isValidEvent(event)) return;
    switch (event.eventType) {
        case EventType::Add:
            result.accepted = orderBook_.matchInto(
                Order(event.orderId, *event.side, *event.orderType, *event.priceCents, *event.quantity),
                result.trades);
            break;
        case EventType::Cancel:
            result.accepted = orderBook_.cancelOrder(event.orderId);
            break;
        case EventType::Modify:
            result.accepted = orderBook_.modifyInto(
                event.orderId, *event.priceCents, *event.quantity, result.trades);
            break;
    }
}
