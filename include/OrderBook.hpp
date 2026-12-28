#pragma once
#include <array>
#include <cstdint>
#include <stdexcept>
#include <map>
#include <utility>
#include <functional>
#include "Trade.hpp"
#include <vector>
#include "OrderIndex.hpp"
#include <list>
#include <optional>
#include <cstddef>
#include "Order.hpp"

struct OrderResult {
    bool accepted;
    std::vector<Trade> trades;
};
class OrderBook {
private:
    static constexpr std::size_t cacheLimit = 4096;
    using Queue = std::list<RestingOrder>;
    using Index = binarybook::detail::OrderIndex;

    // A detached map node owns an empty FIFO. Re-key it only while detached.
    template<class Compare>
    struct Levels {
        using Map = std::map<int, Queue, Compare>;
        using Iterator = typename Map::iterator;
        Map live;
        std::vector<typename Map::node_type> spare;

        // Map iterators survive insertions and erasure of other levels.
        // Zero is never a live limit price. Collisions fall back to the map.
        struct Hint {
            int price{};
            Iterator level{};
        };
        static constexpr unsigned hintBits = 6;
        std::array<Hint, 1u << hintBits> hints{};

        Hint& hint(int price) {
            // High product bits also distribute prices on a power-of-two tick grid.
            const std::uint32_t product = std::uint32_t(price) * 0x9e3779b9u;
            return hints[product >> (32 - hintBits)];
        }

        Iterator existing(int price) {
            auto& slot = hint(price);
            if (slot.price == price) return slot.level;
            auto level = live.find(price);
            if (level == live.end()) throw std::logic_error("missing resting price level");
            slot = {price, level};
            return level;
        }

        Iterator findOrCreate(int price) {
            if (spare.empty()) return live.try_emplace(price).first;
            auto pos = live.lower_bound(price);
            if (pos != live.end() && pos->first == price) return pos;
            auto node = std::move(spare.back());
            spare.pop_back();
            node.key() = price;
            return live.insert(pos, std::move(node));
        }

        Queue& atOrCreate(int price) {
            auto& slot = hint(price);
            if (slot.price != price) slot = {price, findOrCreate(price)};
            return slot.level->second;
        }

        void removeEmpty(Iterator level) {
            if (!level->second.empty()) return;
            // Invalidate before extraction. A colliding price may still be live.
            auto& slot = hint(level->first);
            if (slot.price == level->first) slot = {};
            if (spare.size() < cacheLimit) spare.push_back(live.extract(level));
            else live.erase(level);
        }
    };
    Levels<std::greater<int>> bids_;
    Levels<std::less<int>> asks_;
    Index orderLookup_;
    Queue spare_;
    void restOrder(const RestingOrder& order);
    void recycle(Queue& level, Index::Entry* found);
    // Internal append operations. Only the caller owns the output vector.
    friend class MatchingEngine;
    // External events have passed isValidEvent. Public orders supply the open quantity.
    bool matchInto(int id, Side side, OrderType type, int limit, int remaining,
                   std::vector<Trade>& trades);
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

