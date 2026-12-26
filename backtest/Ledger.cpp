#include "Backtest.hpp"
#include <algorithm>
#include <cstdlib>
#include <limits>
#include <stdexcept>

namespace bt {
namespace {
Money add(Money a, Money b) {
    if ((b > 0 && a > std::numeric_limits<Money>::max() - b) ||
        (b < 0 && a < std::numeric_limits<Money>::min() - b))
        throw std::overflow_error("account exceeds monetary range");
    return a + b;
}
}

void Ledger::fill(int shares, int priceCents, Money feePerShare) {
    // Bound each product, including the worst possible 32-bit order price.
    if (!shares || shares < -100000 || shares > 100000 || priceCents <= 0 ||
        feePerShare < 0 || feePerShare > 1000000 || std::abs(position_ + shares) > 100000)
        throw std::invalid_argument("invalid ledger fill");
    const Money price = Money(priceCents) * cent;
    const Money fee = feePerShare * std::abs(shares);
    fees_ = add(fees_, fee);
    cash_ = add(cash_, -shares * price - fee);
    position_ += shares;
    while (shares && !lots_.empty() && (shares > 0) != (lots_.front().shares > 0)) {
        auto& lot = lots_.front();
        const int closed = (lot.shares > 0 ? 1 : -1) *
                           std::min(std::abs(lot.shares), std::abs(shares));
        realized_ = add(realized_, closed * (price - lot.price));
        cost_ -= closed * lot.price;
        shares += closed;
        lot.shares -= closed;
        if (!lot.shares) lots_.pop_front();
    }
    if (shares) {
        lots_.push_back({shares, price});
        cost_ += shares * price;
    }
}

Account Ledger::mark(Money midpoint) {
    if (midpoint < 0 || midpoint > Money(std::numeric_limits<int>::max()) * cent ||
        (position_ && !midpoint)) throw std::invalid_argument("missing or invalid mark");
    const Money value = midpoint * position_;
    const Money open = value - cost_;
    const Money equity = add(cash_, value);
    if (equity != add(add(realized_, open), -fees_))
        throw std::logic_error("cash and FIFO accounting disagree");
    high_ = std::max(high_, equity);
    if (equity < high_ - std::numeric_limits<Money>::max())
        throw std::overflow_error("drawdown exceeds monetary range");
    return {position_, cash_, realized_, open, fees_, equity, high_ - equity};
}
}
