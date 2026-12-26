#pragma once
#include <map>
#include <functional>
#include "Trade.hpp"
#include <vector>
#include <unordered_map>
#include <list>
#include <optional>
#include <cstddef>
#include "Order.hpp"

struct OrderResult {
    bool accepted;
    std::vector<Trade> trades;
};
struct RestingOrder {
    int id;
    Side side;
    int price;
    int remaining;
    bool operator==(const RestingOrder&) const = default;
};

class OrderBook {
private:
    std::map<int, std::list<Order>, std::greater<int>> bids_;
    std::map<int, std::list<Order>> asks_;
    std::unordered_map<int, std::list<Order>::iterator> orderLookup_;
    // Detached nodes are reused in FIFO lists with the same allocator.
    std::list<Order> spare_;
    void restOrder(const Order& order);
    void recycle(std::list<Order>& level, std::list<Order>::iterator order);
public:
    OrderBook() = default;
    // Copying the index would leave iterators pointing into someone else's book.
    OrderBook(const OrderBook&) = delete;
    OrderBook& operator=(const OrderBook&) = delete;
    std::vector<RestingOrder> snapshot() const;
    std::optional<int> getBestBid() const;
    std::optional<int> getBestAsk() const;
    std::size_t getOrderCount() const;
    OrderResult matchOrder(Order order);
    bool cancelOrder(int orderId);
    OrderResult modifyOrder(int orderId, int newPriceCents, int newRemainingQuantity);
};

