#include "Replay.hpp"
#include <algorithm>
#include <random>
#include <stdexcept>
#include <string>

namespace {
// Independent price-sorted vectors. Equal-price inserts always go after their peers.
struct Reference {
    using Levels = std::vector<RestingOrder>;
    Levels bids, asks;
    std::size_t size() const { return bids.size() + asks.size(); }
    const RestingOrder& at(std::size_t i) const {
        return i < bids.size() ? bids[i] : asks.at(i - bids.size());
    }

    OrderResult apply(const Event& e) {
        auto findId = [&](Levels& v) {
            return std::find_if(v.begin(), v.end(), [&](auto& o){ return o.id == e.orderId; });
        };
        auto bid = findId(bids);
        auto& own = bid != bids.end() ? bids : asks;
        auto it = bid != bids.end() ? bid : findId(asks);
        Side side;
        if (e.eventType == EventType::Add) {
            if (it != own.end()) return {false, {}};
            side = e.side.value();
        } else {
            if (it == own.end()) return {false, {}};
            if (e.eventType == EventType::Cancel || e.quantity == 0) {
                own.erase(it);
                return {true, {}};
            }
            if (e.priceCents.value() <= 0 || e.quantity.value() < 0) return {false, {}};
            if (it->price == e.priceCents && it->remaining >= e.quantity.value()) {
                it->remaining = *e.quantity;
                return {true, {}};
            }
            side = it->side;
            own.erase(it);
        }

        const bool buy = side == Side::Buy;
        const bool market = e.orderType == OrderType::Market;
        int left = e.quantity.value();
        const int price = e.priceCents.value();
        auto& opposite = buy ? asks : bids;
        OrderResult result{true, {}};
        while (left && !opposite.empty()) {
            auto& maker = opposite.front();
            if (!market && (buy ? price < maker.price : price > maker.price)) break;
            const int fill = std::min(left, maker.remaining);
            result.trades.push_back({buy ? e.orderId : maker.id, buy ? maker.id : e.orderId,
                                     maker.price, fill});
            left -= fill;
            maker.remaining -= fill;
            if (!maker.remaining) opposite.erase(opposite.begin());
        }
        if (left && !market) {
            auto& v = buy ? bids : asks;
            auto pos = std::find_if(v.begin(), v.end(), [&](auto& o) {
                return buy ? o.price < price : o.price > price;
            });
            v.insert(pos, {e.orderId, side, price, left});
        }
        return result;
    }
};
}

std::vector<Event> generateEvents(std::size_t count, std::uint32_t seed, std::size_t depth,
                                  int ticksPerSide) {
    constexpr int center = 15000;
    if (!depth || !count || count > 100000000 || ticksPerSide <= 0 || ticksPerSide >= center)
        throw std::invalid_argument("invalid workload");
    std::vector<Event> events;
    events.reserve(count);
    Reference ref;
    std::mt19937 random(seed);
    auto price = [&](Side side) {
        const int ticks = 1 + int(random() % ticksPerSide);
        return center + (side == Side::Buy ? -ticks : ticks);
    };
    for (std::size_t i = 1; i <= count; ++i) {
        const auto action = random() % 100;
        const Side side = random() % 2 ? Side::Buy : Side::Sell;
        const int q = 1 + int(random() % 100);
        Event e{i, EventType::Add, int(i), side, OrderType::Limit, price(side), q};
        if (ref.size() && action < 20) {
            auto& o = ref.at(random() % ref.size());
            const int p = random() % 2 ? o.price : price(o.side);
            e = {i, EventType::Modify, o.id, {}, {}, p, q};
        } else if (ref.size() && action < 35) {
            e.orderType = OrderType::Market;
            e.priceCents = 0;
            e.quantity = 2 * q;
        } else if (ref.size() >= depth) {
            e = {i, EventType::Cancel, ref.at(random() % ref.size()).id, {}, {}, {}, {}};
        } else if (action < 40) {
            e.priceCents = center + (side == Side::Buy ? ticksPerSide : -ticksPerSide);
        }
        ref.apply(e);
        events.push_back(e);
    }
    return events;
}

// Inputs here are well-formed, contiguous generated commands. Malformed inputs
// and out-of-order events are exercised separately in the API tests.
void verifyReplay(const std::vector<Event>& events, bool exhaustive) {
    Reference ref;
    MatchingEngine engine;
    MatchingEngine streaming;
    EventResult reused{};
    for (const auto& e : events) {
        auto expected = ref.apply(e);
        auto got = engine.processEvent(e);
        streaming.processEventInto(e, reused);
        auto require = [&](bool ok) {
            if (!ok) throw std::runtime_error("replay mismatch at " + std::to_string(e.sequenceNumber));
        };
        require(reused.accepted == got.accepted && reused.sequenceNumber == got.sequenceNumber &&
                reused.trades == got.trades && streaming.book().getOrderCount() == ref.size());
        require(got.accepted == expected.accepted && got.sequenceNumber == e.sequenceNumber &&
                got.trades == expected.trades && engine.book().getOrderCount() == ref.size());
        int remaining = e.quantity.value_or(0);
        for (auto& t : got.trades) {
            require(t.quantity > 0 && t.quantity <= remaining && t.buyerOrderId != t.sellerOrderId);
            remaining -= t.quantity;
        }
        auto bid = engine.book().getBestBid(), ask = engine.book().getBestAsk();
        require(!bid || !ask || *bid < *ask);
        if (exhaustive || e.sequenceNumber % 4096 == 0 || &e == &events.back()) {
            auto state = engine.book().snapshot();
            require(state.size() == ref.size() && streaming.book().snapshot() == state);
            for (std::size_t i = 0; i < state.size(); ++i)
                require(state[i].remaining > 0 && state[i] == ref.at(i));
        }
    }
}
