#include "Order.hpp"
#include <cassert>
#include <stdexcept>

static_assert(__cplusplus >= 202002L);

void expectInvalidOrder(OrderType type, int priceCents, int quantity) {
    try {
        Order order(1001, Side::Buy, type, priceCents, quantity);
    } catch (const std::invalid_argument&) {
        return;
    }
    assert(false && "Expected construction to throw std::invalid_argument");
}

int main() {
    Order order(1001, Side::Buy, OrderType::Limit, 15000, 100);
    assert(order.getRemainingQuantity() == 100);
    assert(!order.isFilled());
    assert(!order.isPartiallyFilled());

    bool success = order.fill(40);
    assert(success);
    assert(order.getRemainingQuantity() == 60);
    assert(order.getOriginalQuantity() == 100);
    assert(order.isPartiallyFilled());
    assert(!order.isFilled());

    // Each rejected fill must preserve the partially filled order.
    const int invalidQuantities[] = {61, 0, -10};
    for (int quantity : invalidQuantities) {
        success = order.fill(quantity);
        assert(!success);
        assert(order.getOrderId() == 1001);
        assert(order.getSide() == Side::Buy);
        assert(order.getOrderType() == OrderType::Limit);
        assert(order.getPriceCents() == 15000);
        assert(order.getOriginalQuantity() == 100);
        assert(order.getRemainingQuantity() == 60);
        assert(order.isPartiallyFilled());
        assert(!order.isFilled());
    }

    success = order.fill(60);
    assert(success);
    assert(order.getRemainingQuantity() == 0);
    assert(order.isFilled());
    assert(!order.isPartiallyFilled());

    success = order.fill(1);
    assert(!success);
    assert(order.getRemainingQuantity() == 0);
    assert(order.getOriginalQuantity() == 100);
    assert(order.getOrderId() == 1001);
    assert(order.isFilled());
    assert(!order.isPartiallyFilled());

    expectInvalidOrder(OrderType::Limit, 15000, 0);
    expectInvalidOrder(OrderType::Limit, 15000, -100);
    expectInvalidOrder(OrderType::Limit, 0, 100);
    expectInvalidOrder(OrderType::Limit, -1, 100);
    expectInvalidOrder(OrderType::Market, -1, 100);

    Order marketOrder(1002, Side::Buy, OrderType::Market, 0, 100);
    assert(marketOrder.getPriceCents() == 0);
    assert(marketOrder.getRemainingQuantity() == 100);
    return 0;
}
