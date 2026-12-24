#include "Order.hpp"
#include "OrderBook.hpp"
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


void testOrder() {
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
}

void testOrderBook() {
    OrderBook orderbook;
    assert(orderbook.getBestBid() == std::nullopt);
    assert(orderbook.getBestAsk() == std::nullopt);
    assert(orderbook.getOrderCount() == 0);

    Order order101(101, Side::Buy, OrderType::Limit, 15000, 100);
    bool order101_check = orderbook.addOrder(order101);
    assert(order101_check == true);
    assert(orderbook.getBestBid() == 15000);
    assert(orderbook.getBestAsk() == std::nullopt);
    assert(orderbook.getOrderCount() == 1);

    Order order102(102, Side::Buy, OrderType::Limit, 15005, 50);
    bool order102_check = orderbook.addOrder(order102);
    assert(order102_check == true);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == std::nullopt);
    assert(orderbook.getOrderCount() == 2);

    Order order103(103, Side::Sell, OrderType::Limit, 15020, 75);
    bool order103_check = orderbook.addOrder(order103);
    assert(order103_check == true);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == 15020);
    assert(orderbook.getOrderCount() == 3);

    Order order104(104, Side::Sell, OrderType::Limit, 15010, 25);
    bool order104_check = orderbook.addOrder(order104);
    assert(order104_check == true);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == 15010);
    assert(orderbook.getOrderCount() == 4);

    Order order105(105, Side::Buy, OrderType::Limit, 15005, 30);
    bool order105_check = orderbook.addOrder(order105);
    assert(order105_check == true);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == 15010);
    assert(orderbook.getOrderCount() == 5);

    Order order101_duplicate(101, Side::Buy, OrderType::Limit, 14995, 30);
    bool order101_duplicate_check = orderbook.addOrder(order101_duplicate);
    assert(order101_duplicate_check == false);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == 15010);
    assert(orderbook.getOrderCount() == 5);


    Order order106_market(106, Side::Buy, OrderType::Market, 15005, 30);
    bool order106_market_check = orderbook.addOrder(order106_market);
    assert(!order106_market_check);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == 15010);
    assert(orderbook.getOrderCount() == 5);

    Order order107_fill(107, Side::Buy, OrderType::Limit, 15005, 30);
    order107_fill.fill(30);
    assert(order107_fill.isFilled());
    bool order107_fill_check = orderbook.addOrder(order107_fill);
    assert(order107_fill_check == false);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == 15010);
    assert(orderbook.getOrderCount() == 5);
}

void testTradeParticipants() {
    const Order buy(105, Side::Buy, OrderType::Limit, 15005, 10);
    const Order sell(101, Side::Sell, OrderType::Limit, 15000, 10);

    for (Side incoming : {Side::Buy, Side::Sell}) {
        OrderBook book;
        const bool incomingBuy = incoming == Side::Buy;
        const bool added = book.addOrder(incomingBuy ? sell : buy);
        assert(added);

        const auto trades = book.matchOrder(incomingBuy ? buy : sell);
        assert(trades.size() == 1);
        assert(trades.front().buyerOrderId == 105);
        assert(trades.front().sellerOrderId == 101);
        assert(trades.front().priceCents == (incomingBuy ? 15000 : 15005));
        assert(trades.front().quantity == 10);
        assert(book.getOrderCount() == 0);
        assert(!book.getBestBid() && !book.getBestAsk());
    }
}

int main() {
    testOrder();
    testOrderBook();
    testTradeParticipants();
    return 0;
}
