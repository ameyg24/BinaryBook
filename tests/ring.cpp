#include "EventRing.hpp"
#include <cassert>
#include <thread>

Event sample(int i) {
    return {std::uint64_t(i), EventType::Add, i, i % 2 ? Side::Buy : Side::Sell,
            OrderType::Limit, 1000 + i, i % 7 + 1};
}

int main() {
    EventRing<2> ring;
    Event out{};
    assert(!ring.tryPop(out));
    assert(ring.tryPush(sample(1)));
    assert(ring.tryPush(sample(2)));
    assert(!ring.tryPush(sample(3)));
    assert(ring.tryPop(out) && out.orderId == 1);
    assert(ring.tryPush(sample(3)));
    assert(ring.tryPop(out) && out.orderId == 2);
    assert(ring.tryPop(out) && out.orderId == 3);
    assert(!ring.tryPop(out));

    // Force wraparound and backpressure repeatedly, including capacity one.
    EventRing<1> tiny;
    constexpr int count = 100000;
    std::thread producer([&] {
        for (int i = 1; i <= count; ++i)
            while (!tiny.tryPush(sample(i))) std::this_thread::yield();
    });
    for (int i = 1; i <= count; ++i) {
        while (!tiny.tryPop(out)) std::this_thread::yield();
        auto expected = sample(i);
        assert(out.sequenceNumber == expected.sequenceNumber && out.orderId == i);
        assert(out.side == expected.side && out.priceCents == expected.priceCents);
        assert(out.quantity == expected.quantity && out.orderType == expected.orderType);
    }
    producer.join();
    assert(!tiny.tryPop(out));
}
