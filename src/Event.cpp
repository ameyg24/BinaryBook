#include "Event.hpp"
bool isValidEvent(const Event& event) {
    auto side = event.side;
    auto orderType = event.orderType;
    auto priceCents = event.priceCents;
    auto quantity = event.quantity;
    switch (event.eventType) {
        case EventType::Add:
            if ((side != Side::Buy && side != Side::Sell) ||
                (orderType != OrderType::Limit && orderType != OrderType::Market)) return false;
            if (!side || !orderType || !priceCents || (*orderType == OrderType::Market && *priceCents != 0) || (*orderType == OrderType::Limit && *priceCents <= 0) || !quantity || *quantity <= 0) {
                return false;
            }
            return true;
        case EventType::Cancel:
            if (side || orderType || priceCents || quantity) {
                return false;
            }
            return true;
        case EventType::Modify:
            if (side || orderType || !priceCents || !quantity) {
                return false;
            }
            return true;
    }
    return false;
};
