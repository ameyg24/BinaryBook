#include "OrderBook.hpp"
#include "Order.hpp"
#include <iterator>
std::optional<int> OrderBook::getBestBid() const {
    if (bids_.empty()) return std::nullopt;
    return bids_.begin()->first;
};

std::optional<int> OrderBook::getBestAsk() const {
    if (asks_.empty()) return std::nullopt;
    return asks_.begin()->first;
};

std::size_t OrderBook::getOrderCount() const {
    return orderLookup_.size();
};

bool OrderBook::addOrder(Order order) {
    // reject duplicate orderids
    int orderid_ = order.getOrderId();
    if (orderLookup_.contains(orderid_)) {
        return false;
    }
    // reject market orders
    OrderType type = order.getOrderType();
    if (type == OrderType::Market) return false;
    // reject already filled orders
    if (order.isFilled()) return false;

    Side side = order.getSide();
    int price = order.getPriceCents();
    if (side == Side::Buy) {
        auto& level = bids_[price];
        level.push_back(order);
        orderLookup_[orderid_] = std::prev(level.end());
    } else {
        auto& level = asks_[price];
        level.push_back(order);
        orderLookup_[orderid_] = std::prev(level.end());
    }
    return true;
};