#include "Replay.hpp"
#include <cassert>
#include <limits>
#include <stdexcept>

namespace {
void collisions(Side side) {
    // Prices 1, 56 and 90 share a hint. A different live price can evict
    // a hint without removing any orders from the underlying map.
    OrderBook book;
    auto rest = [&](int id, int price) {
        auto result = book.matchOrder({id, side, OrderType::Limit, price, 1});
        assert(result.accepted && result.trades.empty());
    };
    rest(1, 1);
    rest(2, 56);
    rest(3, 1);
    rest(4, 90);
    assert(book.modifyOrder(1, 1, 2).accepted); // Rejoin behind 3 on a miss.
    assert(book.cancelOrder(2));
    rest(5, std::numeric_limits<int>::max()); // Re-key the detached node.
    rest(6, 56);
    assert(book.cancelOrder(5));
    assert(book.cancelOrder(4));
    assert(book.modifyOrder(6, 1, 3).accepted);
    const std::vector<RestingOrder> expected{
        {3, side, 1, 1}, {1, side, 1, 2}, {6, side, 1, 3}};
    assert(book.snapshot() == expected);

    const auto opposite = side == Side::Buy ? Side::Sell : Side::Buy;
    auto sweep = book.matchOrder({7, opposite, OrderType::Market, 0, 6});
    assert(sweep.accepted && sweep.trades.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto& t = sweep.trades[i];
        assert((side == Side::Buy ? t.buyerOrderId : t.sellerOrderId) == expected[i].id);
        assert(t.priceCents == 1 && t.quantity == expected[i].remaining);
    }
    assert(book.getOrderCount() == 0);
    rest(8, 2);
    rest(9, 1); // A stale hint for the swept price would append to price 2.
    assert(book.getBestBid() == (side == Side::Buy ? std::optional{2} : std::nullopt));
    assert(book.getBestAsk() == (side == Side::Sell ? std::optional{1} : std::nullopt));
    assert(book.cancelOrder(9) && book.cancelOrder(8));
}

void reprice(Side side) {
    const auto opposite = side == Side::Buy ? Side::Sell : Side::Buy;
    const int step = side == Side::Buy ? 1 : -1;
    const int old = 100 - step, better = 100 + step, touch = 100 + 2 * step;
    // Leave a peer at the source, then move the last order. The reference
    // checks every queue position and both result APIs after each request.
    verifyReplay({
        {1, EventType::Add, 1, side, OrderType::Limit, old, 10},
        {2, EventType::Add, 2, side, OrderType::Limit, old, 20},
        {3, EventType::Add, 3, side, OrderType::Limit, 100, 30},
        {4, EventType::Add, 4, opposite, OrderType::Limit, touch, 8},
        {5, EventType::Modify, 1, {}, {}, 100, 5},
        {6, EventType::Modify, 2, {}, {}, better, 7},
        {7, EventType::Add, 2, side, OrderType::Limit, old, 3}, // still active
        {8, EventType::Cancel, 1, {}, {}, {}, {}},
        {9, EventType::Modify, 2, {}, {}, touch, 12}, // equal price crosses, 4 rest
        {10, EventType::Modify, 2, {}, {}, old, 3},
        {11, EventType::Add, 5, opposite, OrderType::Limit, touch, 9},
        {12, EventType::Modify, 2, {}, {}, touch + step, 3}, // through the quote
        {13, EventType::Cancel, 2, {}, {}, {}, {}}, // fully filled
        {14, EventType::Cancel, 3, {}, {}, {}, {}},
        {15, EventType::Modify, 5, {}, {}, 100, 4}, // empty opposite side
        {16, EventType::Cancel, 5, {}, {}, {}, {}}
    }, true);
}

void overflow(Side side) {
    // More distinct levels than the detached node cache can hold. The
    // next pass touches the levels that were erased outright first.
    OrderBook book;
    constexpr int total = 5000;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 1; i <= total; ++i) {
            int price = pass ? total + 1 - i : i;
            auto result = book.matchOrder({price, side, OrderType::Limit, price, 1});
            assert(result.accepted && result.trades.empty());
        }
        for (int price = 1; price <= total; ++price) {
            assert(book.modifyOrder(price, price, 2).accepted);
            assert(book.cancelOrder(price));
        }
        assert(!book.getBestBid() && !book.getBestAsk() && !book.getOrderCount());
    }
}
}

int main() {
    for (Side side : {Side::Buy, Side::Sell}) {
        collisions(side);
        reprice(side);
        overflow(side);
    }
    for (int ticks : {1, 512, 14999})
        verifyReplay(generateEvents(12000, 1287, 128, ticks), true);
    for (int ticks : {-1, 0, 15000}) {
        try {
            generateEvents(1, 42, 1, ticks);
            assert(false);
        } catch (const std::invalid_argument&) {}
    }
}
