#pragma once
#include "Event.hpp"
#include <cstdint>
#include <deque>
#include <iosfwd>
#include <vector>

namespace bt {
using Money = std::int64_t; // millionths of a dollar
using Time = std::int64_t;  // microseconds from the start of the session
constexpr Money cent = 10000;

struct Tick {
    Time time;
    Event event;
};

enum class Strategy { Join, Skew };

struct Config {
    Strategy strategy{Strategy::Join};
    Time delay{0};
    int size{10};
    int limit{50};
    Money fee{300}; // per executed share
};

struct Account {
    int position{};
    Money cash{}, realized{}, unrealized{}, fees{}, equity{}, drawdown{};
    bool operator==(const Account&) const = default;
};

// Signed lots are all on the same side. Close the oldest first on a reversal.
class Ledger {
    struct Lot { int shares; Money price; };
    std::deque<Lot> lots_;
    int position_{};
    Money cash_{}, cost_{}, realized_{}, fees_{}, high_{};
public:
    int position() const { return position_; }
    void fill(int signedShares, int priceCents, Money feePerShare);
    Account mark(Money midpoint);
};

struct Stats {
    Account final;
    Money maxDrawdown{}, markoutSum{};
    std::int64_t fills{}, shares{}, posted{}, orders{}, cancels{}, blocked{}, missed{}, markedShares{};
    std::size_t staleMarks{}, pending{};
    int peakPosition{};
    bool operator==(const Stats&) const = default;
};

// Optional detailed streams never feed back into decisions.
struct Trace {
    std::ostream* equity{};
    std::ostream* fills{};
};

Stats simulate(const std::vector<Tick>& tape, Config config, Trace trace = {});
std::vector<Tick> readCsv(std::istream& input, Time step);
}
