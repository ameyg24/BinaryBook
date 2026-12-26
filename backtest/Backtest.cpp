#include "Backtest.hpp"
#include "MatchingEngine.hpp"
#include <algorithm>
#include <cstdlib>
#include <limits>
#include <ostream>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace bt {
namespace {
struct Quote {
    int id;
    Side side;
    int price{}, remaining{};
    Time decision{}, arrival{};
};
struct Intent {
    Time due, decision;
    int bid, ask;
};
struct Observation {
    Time due;
    int shares, price;
};

class Session {
    Config cfg;
    Trace trace;
    Stats stats;
    Ledger ledger;
    MatchingEngine reference, venue;
    EventResult result;
    Quote buy{-1, Side::Buy}, sell{-2, Side::Sell};
    std::deque<Intent> pending;
    std::deque<Observation> observations;
    Money mark{};
    std::unordered_set<int> ids;

    void dispatch(Event e) {
        e.sequenceNumber = venue.lastSequence() + 1;
        venue.processEventInto(e, result);
    }

    void withdraw(Quote& q, int target) {
        if (!q.remaining || q.price == target) return;
        dispatch({0, EventType::Cancel, q.id, {}, {}, {}, {}});
        if (!result.accepted) throw std::logic_error("missing live quote");
        q.remaining = 0;
        ++stats.cancels;
    }

    void post(Quote& q, int target, const Intent& request) {
        if (q.remaining || !target) return;
        const bool bid = q.side == Side::Buy;
        // Recheck risk at arrival. Fills during transit can reduce the available size.
        const int room = cfg.limit - (bid ? ledger.position() : -ledger.position());
        const int quantity = std::min(room, cfg.size);
        if (!quantity) return;
        auto opposite = bid ? venue.book().getBestAsk() : venue.book().getBestBid();
        if (opposite && (bid ? target >= *opposite : target <= *opposite)) {
            ++stats.blocked;
            return;
        }
        dispatch({0, EventType::Add, q.id, q.side, OrderType::Limit, target, quantity});
        if (!result.accepted || !result.trades.empty()) throw std::logic_error("post-only failure");
        q = {q.id, q.side, target, quantity, request.decision, request.due};
        stats.posted += quantity;
        ++stats.orders;
    }

    void deliver(Time now) {
        while (!pending.empty() && pending.front().due <= now) {
            const auto& request = pending.front();
            withdraw(buy, request.bid);
            withdraw(sell, request.ask);
            post(buy, request.bid, request);
            post(sell, request.ask, request);
            pending.pop_front();
        }
    }

    void record(const Trade& t, const Tick& tick) {
        if (t.buyerOrderId != buy.id && t.sellerOrderId != sell.id) return;
        auto& q = t.buyerOrderId == buy.id ? buy : sell;
        if ((t.buyerOrderId < 0 && t.sellerOrderId < 0) || t.priceCents != q.price ||
            t.quantity > q.remaining || tick.time < q.arrival)
            throw std::logic_error("invalid quote execution");
        const int shares = q.side == Side::Buy ? t.quantity : -t.quantity;
        q.remaining -= t.quantity;
        ledger.fill(shares, t.priceCents, cfg.fee);
        if (std::abs(ledger.position()) > cfg.limit) throw std::logic_error("inventory limit exceeded");
        stats.peakPosition = std::max(stats.peakPosition, std::abs(ledger.position()));
        ++stats.fills;
        stats.shares += t.quantity;
        observations.push_back({tick.time + 1000, shares, t.priceCents});
        if (trace.fills)
            *trace.fills << tick.event.sequenceNumber << ',' << q.decision << ',' << q.arrival
                         << ',' << tick.time << ',' << shares << ',' << t.priceCents << ','
                         << t.quantity * cfg.fee << ',' << ledger.position() << '\n';
    }

    // Value a fill at the last available mark at or before fill time + 1 ms.
    // This queue only contributes to reporting. It cannot feed the strategy.
    void settleBefore(Time next) {
        while (!observations.empty() && observations.front().due < next) {
            auto [due, shares, price] = observations.front();
            const Money delta = shares * (mark - Money(price) * cent);
            if ((delta > 0 && stats.markoutSum > std::numeric_limits<Money>::max() - delta) ||
                (delta < 0 && stats.markoutSum < std::numeric_limits<Money>::min() - delta))
                throw std::overflow_error("markout overflow");
            stats.markoutSum += delta;
            stats.markedShares += std::abs(shares);
            observations.pop_front();
        }
    }

    void step(const Tick& tick) {
        const auto& e = tick.event;
        const auto seq = e.sequenceNumber;
        if (e.orderId <= 0 || seq != reference.lastSequence() + 1 ||
            (e.eventType == EventType::Add && !ids.insert(e.orderId).second))
            throw std::invalid_argument("bad sequence or non-unique positive ID at " + std::to_string(seq));

        settleBefore(tick.time);
        deliver(tick.time);
        reference.processEventInto(e, result);
        if (!result.accepted)
            throw std::invalid_argument("external tape rejected at " + std::to_string(seq));
        dispatch(e);
        // A strategy fill can change which external orders are still resting.
        if (!result.accepted) {
            if (e.eventType == EventType::Add) throw std::logic_error("unexpected add rejection");
            ++stats.missed;
        }
        for (const auto& t : result.trades) record(t, tick);

        const auto bid = reference.book().getBestBid();
        const auto ask = reference.book().getBestAsk();
        int bidPrice = 0, askPrice = 0;
        if (bid && ask) {
            mark = (Money(*bid) + *ask) * (cent / 2);
            bidPrice = *bid;
            askPrice = *ask;
            // Retreat one tick on the side that would increase absolute inventory.
            if (cfg.strategy == Strategy::Skew) {
                if (ledger.position() > 0) --bidPrice;
                if (ledger.position() < 0)
                    askPrice = askPrice == std::numeric_limits<int>::max() ? 0 : askPrice + 1;
            }
        } else {
            ++stats.staleMarks;
        }
        pending.push_back({tick.time + cfg.delay, tick.time, bidPrice, askPrice});
        deliver(tick.time); // zero delay acts after, never during, the triggering update
        const auto a = ledger.mark(mark);
        stats.final = a;
        stats.maxDrawdown = std::max(stats.maxDrawdown, a.drawdown);
        if (trace.equity)
            *trace.equity << seq << ',' << tick.time << ',' << bid.value_or(0) << ','
                          << ask.value_or(0) << ',' << mark << ',' << a.position << ',' << a.cash
                          << ',' << a.realized << ',' << a.unrealized << ',' << a.fees << ','
                          << a.equity << ',' << a.drawdown << ',' << buy.remaining << ','
                          << sell.remaining << '\n';
    }

public:
    Session(Config c, Trace t) : cfg(c), trace(t) {}
    Stats run(const std::vector<Tick>& tape) {
        if (cfg.delay < 0 || cfg.size <= 0 || cfg.limit <= 0 || cfg.limit > 100000 ||
            cfg.size > cfg.limit || cfg.fee < 0 || cfg.fee > 1000000 || tape.empty())
            throw std::invalid_argument("invalid delay, size, limit, fee or empty tape");
        if (trace.equity)
            *trace.equity << "sequence,time_us,bid_cents,ask_cents,mark_micro,position,cash_micro,"
                             "realized_gross_micro,unrealized_micro,fees_micro,equity_micro,"
                             "drawdown_micro,bid_remaining,ask_remaining\n";
        if (trace.fills)
            *trace.fills << "sequence,decision_us,arrival_us,fill_us,signed_shares,price_cents,"
                            "fee_micro,position\n";
        Time last = 0;
        for (auto& tick : tape) {
            if (tick.time < last || tick.time > std::numeric_limits<Time>::max() -
                                               std::max<Time>(cfg.delay, 1000))
                throw std::invalid_argument("invalid tape timestamp");
            step(tick);
            last = tick.time;
        }
        settleBefore(last + 1);
        stats.pending = pending.size();
        return stats;
    }
};
}

Stats simulate(const std::vector<Tick>& tape, Config config, Trace trace) {
    return Session(config, trace).run(tape);
}
}
