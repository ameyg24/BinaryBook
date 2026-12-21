#pragma once
#include <map>
// #include <algorithm>
#include <functional>
#include <unordered_map>
#include <list>
#include <optional>
#include <cstddef>
#include "Order.hpp"
class OrderBook {
private:
    std::map<int, std::list<Order>, std::greater<int>> bids_;
    std::map<int, std::list<Order>> asks_;
    std::unordered_map<int, std::list<Order>::iterator> orderLookup_;
public:
    bool addOrder(Order order);
    std::optional<int> getBestBid() const;
    std::optional<int> getBestAsk() const;
    std::size_t getOrderCount() const;
};