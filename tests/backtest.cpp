#include "Backtest.hpp"
#include "Replay.hpp"
#include <cassert>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>

using namespace bt;
namespace {
template<class F>
void rejects(F f) {
    try { f(); }
    catch (const std::invalid_argument&) { return; }
    assert(false && "expected invalid input");
}

void accounting() {
    Ledger ledger;
    ledger.fill(3, 100, 300);
    ledger.fill(4, 110, 300);
    ledger.fill(-5, 120, 300);
    // FIFO closes 3 at a 20-cent gain and 2 at a 10-cent gain.
    auto a = ledger.mark(115 * cent);
    assert(a.position == 2 && a.realized == 80 * cent && a.unrealized == 10 * cent);
    assert(a.fees == 3600 && a.equity == 896400 && a.cash == -1403600);
    ledger.fill(-5, 90, 300); // close the last two and open a short
    a = ledger.mark(95 * cent);
    assert(a.position == -3 && a.realized == 40 * cent && a.unrealized == -15 * cent);
    assert(a.equity == 244900 && a.drawdown == 651500);
    ledger.fill(4, 80, 300);
    a = ledger.mark(805000);
    assert(a.position == 1 && a.realized == 70 * cent && a.unrealized == 5000);
    assert(a.fees == 6300 && a.equity == 698700 && a.drawdown == 197700);
    rejects([&] { ledger.fill(0, 1, 0); });
    rejects([&] { ledger.mark(0); });
    Ledger loss;
    loss.fill(-5, 99, 0);
    assert(loss.mark(100 * cent).drawdown == 5 * cent); // high water starts at zero
}

void golden(const char* path) {
    std::ifstream file(path);
    auto tape = readCsv(file, 1);
    auto s = simulate(tape, {});
    // At 100 us the sell takes only the shares in front. At 200 us it
    // clears those remaining three shares and reaches five of ours.
    assert(s.fills == 2 && s.shares == 10 && s.peakPosition == 5);
    assert(s.posted == 60 && s.cancels == 4 && s.staleMarks == 3);
    assert(s.final.position == 0 && s.final.realized == 100000 && s.final.fees == 3000);
    assert(s.final.equity == 97000 && s.maxDrawdown == 25000);
    assert(s.markedShares == 10 && s.markoutSum == 100000);
    assert(s == simulate(tape, {}));
    auto noFees = simulate(tape, {.fee=0});
    assert(noFees.final.equity == 100000 && noFees.shares == s.shares);
    auto capped = simulate(tape, {.size=2, .limit=2});
    assert(capped.peakPosition == 2 && capped.shares == 4 && capped.final.position == 0);
    assert(simulate(tape, {.delay=5000}).orders == 0);

    // A quote sent at 10 arrives just before the external event at 200.
    tape.resize(4);
    auto tie = simulate(tape, {.delay=190});
    assert(tie.final.position == 5 && tie.markedShares == 0);
    assert(simulate(tape, {.delay=191}).fills == 0);
    assert(simulate(tape, {}).final.equity == 48500);
    // Changing the future cannot change earlier executions or marks.
    std::ostringstream earlier, later;
    simulate(tape, {}, {&earlier});
    tape.push_back({201, {5, EventType::Add, 8, Side::Buy, OrderType::Limit, 10, 5}});
    auto shock = simulate(tape, {}, {&later});
    assert(later.str().starts_with(earlier.str()));
    assert(shock.final.equity < 0 && shock.maxDrawdown > 0);
}

void delayedQuotes() {
    std::istringstream source(
        "time_us,sequence,action,id,side,type,price,quantity\n"
        "0,1,ADD,1,BUY,LIMIT,100,1\n"
        "10,2,ADD,2,SELL,LIMIT,102,1\n"
        "20,3,CANCEL,2,,,,\n"
        "30,4,ADD,3,SELL,LIMIT,101,1\n"
        "40,5,CANCEL,1,,,,\n"
        "50,6,MODIFY,3,,,99,1\n"
        "110,7,ADD,4,BUY,LIMIT,97,3\n");
    auto tape = readCsv(source, 1);
    auto r = simulate(tape, {.delay=100});
    assert(r.blocked == 1 && r.fills == 0 && r.final.position == 0);
    // Delayed cancellation leaves the passive quote open for another 100 us.
    tape.resize(2);
    tape.push_back({120, {3, EventType::Cancel, 1, {}, {}, {}, {}}});
    tape.push_back({150, {4, EventType::Add, 3, Side::Sell, OrderType::Market, 0, 5}});
    assert(simulate(tape, {}).fills == 0);
    assert(simulate(tape, {.delay=100}).final.position == 5);
}

void skewAndMarkout() {
    // The second bid backs away by a cent only if the first fill made us long.
    std::vector<Tick> tape{
        {0, {1, EventType::Add, 1, Side::Buy, OrderType::Limit, 100, 1}},
        {1, {2, EventType::Add, 2, Side::Sell, OrderType::Limit, 102, 1}},
        {2, {3, EventType::Add, 3, Side::Sell, OrderType::Market, 0, 3}},
        {3, {4, EventType::Add, 4, Side::Buy, OrderType::Limit, 100, 1}},
        {4, {5, EventType::Add, 5, Side::Sell, OrderType::Market, 0, 3}},
        {1002, {6, EventType::Add, 6, Side::Buy, OrderType::Limit, 98, 1}},
        {1002, {7, EventType::Modify, 6, {}, {}, 96, 1}}
    };
    auto join = simulate(tape, {});
    auto skew = simulate(tape, {.strategy=Strategy::Skew});
    assert(join.final.position == 4 && skew.final.position == 4);
    assert(skew.final.equity == join.final.equity + 2 * cent);
    // Use both updates at exactly 1 ms. Exclude the second fill's incomplete horizon.
    assert(join.markedShares == 2 && join.markoutSum == -2 * cent);
    assert(skew.markedShares == 2 && skew.markoutSum == -2 * cent);
}

void badInputs() {
    for (const auto text : {"", "1,ADD,1,BUY,LIMIT,100,1,extra", "2,ADD,1,BUY,LIMIT,100,1",
                            "1,CANCEL,7,,,,", "1,ADD,-1,BUY,LIMIT,100,2",
                            "1,ADD,1,BUY,LIMIT,0,1", "1,ADD,1,BUY,LIMIT,100,1\n2,ADD,1,SELL,MARKET,0,1",
                            "time_us,sequence,action,id,side,type,price,quantity\n"
                            "7,1,ADD,1,BUY,LIMIT,100,1\n6,2,CANCEL,1,,,,"}) {
        rejects([&] {
            std::istringstream input(text);
            simulate(readCsv(input, 1), {});
        });
    }
    std::istringstream input("sequence,action,id,side,type,price,quantity\r\n"
                             "1,ADD,1,BUY,LIMIT,100,2\r\n2,CANCEL,1,,,,\r\n");
    auto tape = readCsv(input, 12);
    assert(tape.back().time == 12 && simulate(tape, {}).final.equity == 0);
    rejects([&] { simulate(tape, {.limit=0}); });
    rejects([&] { simulate(tape, {.fee=-1}); });
    rejects([&] { simulate(tape, {.delay=std::numeric_limits<Time>::max()}); });
}

void replay() {
    std::vector<Tick> tape;
    for (const auto& e : generateEvents(10000, 42, 64))
        tape.push_back({Time(tape.size()) * 20, e});
    for (auto strategy : {Strategy::Join, Strategy::Skew}) {
        for (auto delay : {0, 100, 10000}) {
            Config c{strategy, delay, 7, 11, 123};
            auto r = simulate(tape, c);
            assert(r == simulate(tape, c));
            assert(r.shares > 0 && r.shares <= r.posted && r.peakPosition <= c.limit);
            assert(r.final.fees == r.shares * c.fee && r.markedShares <= r.shares);
            assert(r.maxDrawdown >= r.final.drawdown && r.final.drawdown >= 0);
            c.fee = 0;
            auto free = simulate(tape, c);
            assert(free.shares == r.shares && free.final.equity - r.final.equity == r.final.fees);
        }
    }
}
}

int main(int argc, char** argv) {
    assert(argc == 2);
    accounting();
    golden(argv[1]);
    delayedQuotes();
    skewAndMarkout();
    badInputs();
    replay();
}
