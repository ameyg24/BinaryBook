#include "Order.hpp"
#include "OrderBook.hpp"
#include "Trade.hpp"
#include <array>
#include <span>

static_assert(__cplusplus >= 202002L);
int main() {
    constexpr std::array quantities{100, 40, 60};
    const std::span<const int> values{quantities};
    return values[0] - values[1] == values[2] ? 0 : 1;
}
