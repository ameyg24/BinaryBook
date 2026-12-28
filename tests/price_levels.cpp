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
