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

bool OrderBook::restOrder(Order order) {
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
                level.pop_front();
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
    if (!orderLookup_.contains(orderId)) return false;
    auto iterator = orderLookup_[orderId];
    auto side = iterator->getSide();
    auto price = iterator->getPriceCents();
    if (side == Side::Buy) {
        bids_[price].erase(iterator);
        if (bids_[price].empty()) bids_.erase(price);
    } else {
        asks_[price].erase(iterator);
        if (asks_[price].empty()) asks_.erase(price);
    }
    orderLookup_.erase(orderId);
    return true;
};

OrderResult OrderBook::modifyOrder(int orderId, int newPriceCents, int newRemainingQuantity) {
    OrderResult res{false, {}};
    auto it = orderLookup_.find(orderId);
    if (it == orderLookup_.end() || newRemainingQuantity < 0) return res;
    if (newRemainingQuantity == 0) {
        cancelOrder(orderId);
        res.accepted = true;
        return res;
    }
    if (newPriceCents <= 0) return res;
    auto orderIt = it->second;
    if (orderIt->getPriceCents() == newPriceCents ) {
        if (orderIt->getRemainingQuantity() == newRemainingQuantity) {
            res.accepted = true;
            return res;
        }
        if (orderIt->getRemainingQuantity() > newRemainingQuantity) {
            orderIt->reduceQuantity(newRemainingQuantity);
            res.accepted = true;
            return res;
        }
    }
    Order new_order(orderId, orderIt->getSide(), orderIt->getOrderType(), newPriceCents, newRemainingQuantity);
    cancelOrder(orderId);
    return matchOrder(new_order);

};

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
