#include "OrderBook.hpp"
#include "Order.hpp"
#include <iterator>
#include <algorithm>
#include <stdexcept>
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

void OrderBook::recycle(Queue& level, Index::Entry* found) {
    auto order = found->order;
    orderLookup_.erase(found);
    if (spare_.size() < cacheLimit) {
        spare_.splice(spare_.end(), level, order);
    } else {
        level.erase(order);
    }
}

void OrderBook::restOrder(const RestingOrder& order) {
    orderLookup_.prepareInsert();
    const int price = order.price;
    auto& level = order.side == Side::Buy ? bids_.atOrCreate(price) : asks_.atOrCreate(price);
    if (spare_.empty()) {
        level.push_back(order);
    } else {
        auto node = spare_.begin();
        *node = order;
        level.splice(level.end(), spare_, node);
    }
    orderLookup_.insertUnique(order.id, std::prev(level.end()));
}

OrderResult OrderBook::matchOrder(Order order) {
    OrderResult res{};
    res.accepted = matchInto(order.getOrderId(), order.getSide(), order.getOrderType(),
                             order.getPriceCents(), order.getRemainingQuantity(), res.trades);
    return res;
}

bool OrderBook::matchInto(int id, Side side, OrderType type, int limit, int remaining,
                          std::vector<Trade>& trades) {
    const bool buy = side == Side::Buy;
    const bool market = type == OrderType::Market;
    if (remaining <= 0 || limit < 0 || (!market && !limit) || orderLookup_.find(id)) return false;
    auto match = [&](auto& levels) {
        while (remaining > 0 && !levels.live.empty()) {
            auto best = levels.live.begin();
            const int price = best->first;
            if (!market && (buy ? price > limit : price < limit)) break;

            auto& queue = best->second;
            auto& maker = queue.front();
            const int quantity = std::min(remaining, maker.remaining);
            if (quantity <= 0) throw std::logic_error("nonpositive resting quantity");

            trades.push_back({buy ? id : maker.id, buy ? maker.id : id, price, quantity});
            remaining -= quantity;
            maker.remaining -= quantity;
            if (maker.remaining == 0) {
                recycle(queue, orderLookup_.find(maker.id));
                levels.removeEmpty(best);
            }
        }
    };
    if (buy) match(asks_);
    else match(bids_);

    if (remaining > 0 && !market)
        restOrder({id, side, limit, remaining});
    return true;
}

bool OrderBook::cancelOrder(int orderId) {
    auto found = orderLookup_.find(orderId);
    if (!found) return false;
    const auto node = found->order;
    auto remove = [&](auto& levels) {
        auto level = levels.existing(node->price);
        recycle(level->second, found);
        levels.removeEmpty(level);
    };
    if (node->side == Side::Buy) remove(bids_);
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
    if (!it || newRemainingQuantity < 0) return false;
    if (newRemainingQuantity == 0) return cancelOrder(orderId);
    if (newPriceCents <= 0) return false;
    auto node = it->order;
    if (node->price == newPriceCents) {
        // On the same level, only an increase gives up FIFO priority.
        if (newRemainingQuantity > node->remaining) {
            auto& queue = node->side == Side::Buy ? bids_.existing(newPriceCents)->second
                                                  : asks_.existing(newPriceCents)->second;
            queue.splice(queue.end(), queue, node);
        }
        node->remaining = newRemainingQuantity;
        return true;
    }
    const Side side = node->side;
    const bool buy = side == Side::Buy;
    const auto opposite = buy ? getBestAsk() : getBestBid();
    if (!opposite || (buy ? newPriceCents < *opposite : newPriceCents > *opposite)) {
        // A passive replacement loses priority but keeps its ID and list
        // iterator. Inserting a destination level preserves the source iterator.
        auto moveToBack = [&](auto& levels) {
            auto source = levels.existing(node->price);
            auto& destination = levels.atOrCreate(newPriceCents);
            destination.splice(destination.end(), source->second, node);
            node->price = newPriceCents;
            node->remaining = newRemainingQuantity;
            levels.removeEmpty(source);
        };
        if (buy) moveToBack(bids_);
        else moveToBack(asks_);
        return true;
    }
    // A marketable replacement can fill, so remove its ID before matching.
    cancelOrder(orderId);
    return matchInto(orderId, side, OrderType::Limit, newPriceCents, newRemainingQuantity, trades);
}

std::vector<RestingOrder> OrderBook::snapshot() const {
    std::vector<RestingOrder> out;
    out.reserve(orderLookup_.size());
    auto append = [&](const auto& levels, Side side) {
        for (const auto& [price, queue] : levels) {
            for (const auto& order : queue) {
                out.push_back({order.id, side, price, order.remaining});
            }
        }
    };
    append(bids_.live, Side::Buy);
    append(asks_.live, Side::Sell);
    return out;
}
