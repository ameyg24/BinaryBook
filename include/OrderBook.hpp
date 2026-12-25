#pragma once
#include <map>
// #include <algorithm>
#include <functional>
#include "Trade.hpp"
#include <vector>
#include <unordered_map>
#include <list>
#include <optional>
#include <cstddef>
#include "Order.hpp"

struct ModifyResult {
    bool accepted;
    std::vector<Trade> trades;
};
class OrderBook {
private:
    std::map<int, std::list<Order>, std::greater<int>> bids_;
    std::map<int, std::list<Order>> asks_; // (price, list of orders (list is used here because cpp list is a doubly linked list (need to iterate through every element to get to a specific element)))
    std::unordered_map<int, std::list<Order>::iterator> orderLookup_;
public:
    bool addOrder(Order order);
    std::optional<int> getBestBid() const;
    std::optional<int> getBestAsk() const;
    std::size_t getOrderCount() const;
    std::vector<Trade> matchOrder(Order order);
    bool cancelOrder(int orderId);
    ModifyResult modifyOrder(int orderId, int newPriceCents, int newRemainingQuantity);
};

