#include "OrderBook.hpp"
#include "Replay.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <limits>
#include <vector>

namespace {
void wraparound() {
    // In the initial 16 slots, 8, 21 and 42 hash to slot 15 and 0 hashes
    // to slot 0. An erase sometimes has to skip a key already at home.
    std::array add{0, 8, 21, 42};
    do {
        std::array remove{0, 8, 21, 42};
        do {
            OrderBook book;
            std::vector<RestingOrder> expected;
            for (int id : add) {
                assert(book.matchOrder({id, Side::Buy, OrderType::Limit, 100, 3}).accepted);
                expected.push_back({id, Side::Buy, 100, 3});
            }
            for (int id : remove) {
                assert(book.cancelOrder(id));
                assert(!book.cancelOrder(id));
                std::erase_if(expected, [id](auto& o) { return o.id == id; });
                for (const auto& other : expected) {
                    assert(!book.matchOrder({other.id, Side::Sell, OrderType::Market, 0, 1}).accepted);
                    assert(book.modifyOrder(other.id, 100, 3).accepted);
                }
                assert(book.getOrderCount() == expected.size() && book.snapshot() == expected);
            }
        } while (std::next_permutation(remove.begin(), remove.end()));
    } while (std::next_permutation(add.begin(), add.end()));
}

void extremesAndReuse() {
    const int lo = std::numeric_limits<int>::min(), hi = std::numeric_limits<int>::max();
    OrderBook book;
    for (int pass = 0; pass < 2; ++pass) {
        for (int id : {lo, hi, -1, -2, 0})
            assert(book.matchOrder({id, Side::Sell, OrderType::Limit, 101, 2}).accepted);
        assert(book.modifyOrder(lo, 100, 1).accepted);
        assert(book.cancelOrder(-2));
        auto r = book.matchOrder({7, Side::Buy, OrderType::Market, 0, 7});
        assert(r.accepted && r.trades.size() == 4 && book.getOrderCount() == 0);
        assert(r.trades[0].sellerOrderId == lo && r.trades[1].sellerOrderId == hi);
        assert(r.trades[2].sellerOrderId == -1 && r.trades[3].sellerOrderId == 0);
    }
}

void remappedReplay() {
    // Exercise growth and erasure with sparse, signed and strided IDs. Apply
    // the same bijection to every mention, including cancels and modifies.
    for (std::uint32_t factor : {65536u, 0x9e3779b9u}) {
        auto tape = generateEvents(12000, 4099, 256);
        for (auto& event : tape)
            event.orderId = static_cast<int>(std::uint32_t(event.orderId) * factor);
        verifyReplay(tape, true);
    }
}
}

int main() {
    wraparound();
    extremesAndReuse();
    remappedReplay();
}
