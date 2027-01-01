#include "EventRing.hpp"
#include <cassert>
#include <limits>
#include <stdexcept>
#include <thread>

Event sample(int i) {
    return {std::uint64_t(i), EventType::Add, i, i % 2 ? Side::Buy : Side::Sell,
            OrderType::Limit, 1000 + i, i % 7 + 1};
}

void checkEvent(const Event& event, int id) {
    const auto expected = sample(id);
    assert(event.sequenceNumber == expected.sequenceNumber && event.orderId == id);
    assert(event.eventType == expected.eventType && event.side == expected.side);
    assert(event.orderType == expected.orderType && event.priceCents == expected.priceCents);
    assert(event.quantity == expected.quantity);
}

void boundedDrain() {
    EventRing<4> ring;
    int next = 1;
    auto visit = [&](const Event& e) { checkEvent(e, next++); };
    assert(ring.consumeUpTo(4, visit) == 0);
    for (int i = 1; i <= 4; ++i) assert(ring.tryPush(sample(i)));
    assert(ring.consumeUpTo(0, visit) == 0 && next == 1);
    assert(ring.consumeUpTo(3, [&](const Event& e) {
        // Even the first slot remains borrowed during the third visit.
        assert(!ring.tryPush(sample(5)));
        visit(e);
    }) == 3);
    Event out{};
    assert(ring.tryPop(out));
    visit(out);
    // Shift both cursors away from slot zero, then visit a wrapped prefix.
    assert(ring.tryPush(sample(5)));
    assert(ring.consumeUpTo(4, visit) == 1);
    for (int i = 6; i <= 9; ++i) assert(ring.tryPush(sample(i)));
    assert(ring.consumeUpTo(std::numeric_limits<std::size_t>::max(), visit) == 4);
    assert(next == 10 && !ring.tryPop(out));
}

void interruptedDrain() {
    EventRing<4> ring;
    for (int i = 1; i <= 4; ++i) assert(ring.tryPush(sample(i)));
    try {
        ring.consumeUpTo(4, [](const Event& event) {
            if (event.orderId == 3) throw std::runtime_error("interrupted");
        });
        assert(false);
    } catch (const std::runtime_error&) {}
    assert(ring.tryPush(sample(5)) && ring.tryPush(sample(6)));
    assert(!ring.tryPush(sample(7)));
    int next = 3;
    auto visit = [&](const Event& e) { checkEvent(e, next++); };
    // The cached publication covers the two unprocessed original events.
    assert(ring.consumeUpTo(4, visit) == 2);
    assert(ring.consumeUpTo(4, visit) == 2);
    assert(next == 7 && ring.consumeUpTo(4, visit) == 0);
}

void admissionLimit() {
    EventRing<4> ring;
    assert(!ring.tryPushBelow(sample(1), 0));
    for (int i = 1; i <= 4; ++i) assert(ring.tryPush(sample(i)));
    assert(!ring.tryPushBelow(sample(5), std::numeric_limits<std::size_t>::max()));

    // Lower the bound while four events are outstanding. The ring keeps
    // all four, and waits for occupancy to drop strictly below two.
    int next = 1;
    auto visit = [&](const Event& e) { checkEvent(e, next++); };
    assert(ring.consumeUpTo(1, visit) == 1);
    assert(!ring.tryPushBelow(sample(5), 2));
    assert(ring.consumeUpTo(1, visit) == 1);
    assert(!ring.tryPushBelow(sample(5), 2));
    assert(ring.consumeUpTo(1, visit) == 1);
    assert(ring.tryPushBelow(sample(5), 2));
    assert(!ring.tryPushBelow(sample(6), 2));
    // The cached publication ends at event 4. Refresh it on the next drain.
    assert(ring.consumeUpTo(2, visit) == 1);
    assert(ring.tryPushBelow(sample(6), 2));
    assert(ring.consumeUpTo(2, [&](const Event& e) {
        // Both slots count until the entire prefix is released.
        assert(!ring.tryPushBelow(sample(7), 2));
        visit(e);
    }) == 2);
    assert(ring.tryPushBelow(sample(7), 1));
    assert(!ring.tryPushBelow(sample(8), 1));
    assert(ring.tryPush(sample(8)));
    assert(ring.consumeUpTo(4, visit) == 2 && next == 9);
}

void concurrentDrain(bool limitPending) {
    EventRing<16> ring;
    constexpr int count = 100003;
    std::thread producer([&] {
        for (int i = 1; i <= count; ++i) {
            const auto event = sample(i);
            // Change the limit across wraparound, including one outstanding event.
            while (!(limitPending ? ring.tryPushBelow(event, 1 + i % 11) : ring.tryPush(event)))
                std::this_thread::yield();
        }
    });
    int next = 1;
    while (next <= count) {
        const auto before = next;
        const auto size = ring.consumeUpTo(7, [&](const Event& e) {
            checkEvent(e, next);
            if (next % 257 == 0) std::this_thread::yield();
            checkEvent(e, next++);
        });
        assert(size <= 7 && next == before + static_cast<int>(size));
        if (!size) std::this_thread::yield();
    }
    producer.join();
    Event out{};
    assert(next == count + 1 && !ring.tryPop(out));
}

int main() {
    boundedDrain();
    interruptedDrain();
    admissionLimit();
    concurrentDrain(false);
    concurrentDrain(true);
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
        checkEvent(out, i);
    }
    producer.join();
    assert(!tiny.tryPop(out));
}
