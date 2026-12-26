#include "OrderBook.hpp"
#include "Order.hpp"
#include <iterator>
#include <algorithm>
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

void OrderBook::recycle(std::list<Order>& level, std::list<Order>::iterator order) {
    if (spare_.size() < 4096) spare_.splice(spare_.end(), level, order);
    else level.erase(order);
}

void OrderBook::restOrder(const Order& order) {
    const int price = order.getPriceCents();
    auto& level = order.getSide() == Side::Buy ? bids_[price] : asks_[price];
    if (spare_.empty()) {
        level.push_back(order);
    } else {
        auto node = spare_.begin();
        *node = order;
        level.splice(level.end(), spare_, node);
    }
    orderLookup_.emplace(order.getOrderId(), std::prev(level.end()));
}

OrderResult OrderBook::matchOrder(Order order) {
    OrderResult res{false, {}};
    bool isMarket = (order.getOrderType() == OrderType::Market);
    if (order.isFilled() || orderLookup_.contains(order.getOrderId())) return res;
    res.accepted = true;
    auto match = [&] (auto& oppositeBook) {
        while (order.getRemainingQuantity() > 0 && !oppositeBook.empty()) {
            if (!isMarket) {
                if (order.getSide() == Side::Buy) {
                    if (oppositeBook.begin()->first > order.getPriceCents()) break;
                } else {
                    if (oppositeBook.begin()->first < order.getPriceCents()) break;
                }
            }
            auto best_option = oppositeBook.begin();
            int price = best_option->first;
            auto& level = best_option->second;

            auto& restingOrder = level.front();
            int trade_quantity = std::min(order.getRemainingQuantity(), restingOrder.getRemainingQuantity());
            order.fill(trade_quantity);
            restingOrder.fill(trade_quantity);

            int buyer_id = order.getSide() == Side::Buy ? order.getOrderId() : restingOrder.getOrderId();
            int seller_id = order.getSide() == Side::Sell ? order.getOrderId() : restingOrder.getOrderId();
            Trade trade(buyer_id, seller_id, price, trade_quantity);
            res.trades.push_back(trade);

            if (restingOrder.isFilled()) {
                orderLookup_.erase(restingOrder.getOrderId());
                recycle(level, level.begin());
                if (level.empty()) {
                    oppositeBook.erase(best_option);
                }
            }
        }
    };
    if (order.getSide() == Side::Buy) {
        match(asks_);
    } else {
        match(bids_);
    }
    if (!order.isFilled() && !isMarket) {
        restOrder(order);
    }

    return res;
};

bool OrderBook::cancelOrder(int orderId) {
    auto found = orderLookup_.find(orderId);
    if (found == orderLookup_.end()) return false;
    const auto node = found->second;
    auto remove = [&](auto& levels) {
        auto level = levels.find(node->getPriceCents());
        recycle(level->second, node);
        if (level->second.empty()) levels.erase(level);
    };
    if (node->getSide() == Side::Buy) remove(bids_);
    else remove(asks_);
    orderLookup_.erase(found);
    return true;
}

OrderResult OrderBook::modifyOrder(int orderId, int newPriceCents, int newRemainingQuantity) {
    auto it = orderLookup_.find(orderId);
    if (it == orderLookup_.end() || newRemainingQuantity < 0) return {false, {}};
    if (newRemainingQuantity == 0) return {cancelOrder(orderId), {}};
    if (newPriceCents <= 0) return {false, {}};
    auto node = it->second;
    if (node->getPriceCents() == newPriceCents) {
        if (node->getRemainingQuantity() == newRemainingQuantity) return {true, {}};
        if (node->getRemainingQuantity() > newRemainingQuantity)
            return {node->reduceQuantity(newRemainingQuantity), {}};
        // The book is uncrossed, so increasing at the same price only loses priority.
        auto& queue = node->getSide() == Side::Buy ? bids_.at(newPriceCents) : asks_.at(newPriceCents);
        *node = Order(orderId, node->getSide(), OrderType::Limit, newPriceCents, newRemainingQuantity);
        queue.splice(queue.end(), queue, node);
        return {true, {}};
    }
    Order replacement(orderId, node->getSide(), OrderType::Limit, newPriceCents, newRemainingQuantity);
    cancelOrder(orderId);
    return matchOrder(replacement);
}

std::vector<RestingOrder> OrderBook::snapshot() const {
    std::vector<RestingOrder> out;
    out.reserve(orderLookup_.size());
    auto append = [&](const auto& levels, Side side) {
        for (const auto& [price, queue] : levels) {
            for (const auto& order : queue) {
                out.push_back({order.getOrderId(), side, price, order.getRemainingQuantity()});
            }
        }
    };
    append(bids_, Side::Buy);
    append(asks_, Side::Sell);
    return out;
}
