#pragma once
#include <map>
#include <utility>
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
    static constexpr std::size_t cacheLimit = 4096;
    using Queue = std::list<Order>;
    using Index = std::unordered_map<int, Queue::iterator>;

    // A detached map node owns an empty FIFO. Re-key it only while detached.
    template<class Compare>
    struct Levels {
        using Map = std::map<int, Queue, Compare>;
        Map live;
        std::vector<typename Map::node_type> spare;

        Queue& atOrCreate(int price) {
            if (spare.empty()) return live[price];
            auto pos = live.lower_bound(price);
            if (pos != live.end() && pos->first == price) return pos->second;
            auto node = std::move(spare.back());
            spare.pop_back();
            node.key() = price;
            return live.insert(pos, std::move(node))->second;
        }

        void removeEmpty(typename Map::iterator level) {
            if (!level->second.empty()) return;
            if (spare.size() < cacheLimit) spare.push_back(live.extract(level));
            else live.erase(level);
        }
    };
    Levels<std::greater<int>> bids_;
    Levels<std::less<int>> asks_;
    Index orderLookup_;
    Queue spare_;
    std::vector<Index::node_type> spareIds_;
    void restOrder(const Order& order);
    void recycle(Queue& level, Index::iterator found);
    // Internal append operations. Only the caller owns the output vector.
    friend class MatchingEngine;
    bool matchInto(Order order, std::vector<Trade>& trades);
    bool modifyInto(int id, int price, int quantity, std::vector<Trade>& trades);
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

