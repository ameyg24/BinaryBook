#include "OrderBook.hpp"
#include "Order.hpp"
#include <iterator>
#include <algorithm>
std::optional<int> OrderBook::getBestBid() const {
    if (bids_.live.empty()) return std::nullopt;
    return bids_.live.begin()->first;
};

std::optional<int> OrderBook::getBestAsk() const {
    if (asks_.live.empty()) return std::nullopt;
    return asks_.live.begin()->first;
};

std::size_t OrderBook::getOrderCount() const {
    return orderLookup_.size();
};

void OrderBook::recycle(Queue& level, Index::iterator found) {
    auto order = found->second;
    if (spare_.size() < cacheLimit) {
        spareIds_.push_back(orderLookup_.extract(found));
        spare_.splice(spare_.end(), level, order);
    } else {
        orderLookup_.erase(found);
        level.erase(order);
    }
}

void OrderBook::restOrder(const Order& order) {
    const int price = order.getPriceCents();
    auto& level = order.getSide() == Side::Buy ? bids_.atOrCreate(price) : asks_.atOrCreate(price);
    if (spare_.empty()) {
        level.push_back(order);
        orderLookup_.emplace(order.getOrderId(), std::prev(level.end()));
    } else {
        auto node = spare_.begin();
        *node = order;
        level.splice(level.end(), spare_, node);
        auto entry = std::move(spareIds_.back());
        spareIds_.pop_back();
        entry.key() = order.getOrderId();
        entry.mapped() = node;
        orderLookup_.insert(std::move(entry));
    }
}

OrderResult OrderBook::matchOrder(Order order) {
    OrderResult res{};
    res.accepted = matchInto(order, res.trades);
    return res;
}

bool OrderBook::matchInto(Order order, std::vector<Trade>& trades) {
    bool isMarket = (order.getOrderType() == OrderType::Market);
    if (order.isFilled() || orderLookup_.contains(order.getOrderId())) return false;
    auto match = [&] (auto& levels) {
        auto& oppositeBook = levels.live;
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
            trades.push_back(trade);

            if (restingOrder.isFilled()) {
                recycle(level, orderLookup_.find(restingOrder.getOrderId()));
                levels.removeEmpty(best_option);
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

    return true;
}

bool OrderBook::cancelOrder(int orderId) {
    auto found = orderLookup_.find(orderId);
    if (found == orderLookup_.end()) return false;
    const auto node = found->second;
    auto remove = [&](auto& levels) {
        auto level = levels.live.find(node->getPriceCents());
        recycle(level->second, found);
        levels.removeEmpty(level);
    };
    if (node->getSide() == Side::Buy) remove(bids_);
    else remove(asks_);
    return true;
}

OrderResult OrderBook::modifyOrder(int orderId, int newPriceCents, int newRemainingQuantity) {
    OrderResult res{};
    res.accepted = modifyInto(orderId, newPriceCents, newRemainingQuantity, res.trades);
    return res;
}

bool OrderBook::modifyInto(int orderId, int newPriceCents, int newRemainingQuantity,
                           std::vector<Trade>& trades) {
    auto it = orderLookup_.find(orderId);
    if (it == orderLookup_.end() || newRemainingQuantity < 0) return false;
    if (newRemainingQuantity == 0) return cancelOrder(orderId);
    if (newPriceCents <= 0) return false;
    auto node = it->second;
    if (node->getPriceCents() == newPriceCents) {
        if (node->getRemainingQuantity() == newRemainingQuantity) return true;
        if (node->getRemainingQuantity() > newRemainingQuantity)
            return node->reduceQuantity(newRemainingQuantity);
        // The book is uncrossed, so increasing at the same price only loses priority.
        auto& queue = node->getSide() == Side::Buy ? bids_.live.at(newPriceCents) : asks_.live.at(newPriceCents);
        *node = Order(orderId, node->getSide(), OrderType::Limit, newPriceCents, newRemainingQuantity);
        queue.splice(queue.end(), queue, node);
        return true;
    }
    Order replacement(orderId, node->getSide(), OrderType::Limit, newPriceCents, newRemainingQuantity);
    cancelOrder(orderId);
    return matchInto(replacement, trades);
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
    append(bids_.live, Side::Buy);
    append(asks_.live, Side::Sell);
    return out;
}
