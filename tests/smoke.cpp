#include "Event.hpp"
#include "EventCsv.hpp"
#include "MatchingEngine.hpp"
#include "Order.hpp"
#include "OrderBook.hpp"
#include <cassert>
#include <limits>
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

void testQuantityReductions() {
    Order order(101, Side::Buy, OrderType::Limit, 15000, 100);
    bool success = order.reduceQuantity(80);
    assert(success && order.getRemainingQuantity() == 80);
    assert(order.getFilledQuantity() == 0 && !order.isPartiallyFilled());

    success = order.fill(30);
    assert(success && order.getRemainingQuantity() == 50);
    for (int target : {-1, 0, 50, 51}) {
        success = order.reduceQuantity(target);
        assert(!success);
        assert(order.getRemainingQuantity() == 50);
        assert(order.getFilledQuantity() == 30);
    }

    success = order.reduceQuantity(20);
    assert(success && order.getRemainingQuantity() == 20);
    assert(order.getFilledQuantity() == 30 && order.isPartiallyFilled());
    success = order.fill(20);
    assert(success && order.isFilled() && !order.isPartiallyFilled());
    assert(order.getRemainingQuantity() == 0);
    assert(order.getOriginalQuantity() == 100 && order.getFilledQuantity() == 50);
}

void testOrderBook() {
    OrderBook orderbook;
    assert(orderbook.getBestBid() == std::nullopt);
    assert(orderbook.getBestAsk() == std::nullopt);
    assert(orderbook.getOrderCount() == 0);

    Order order101(101, Side::Buy, OrderType::Limit, 15000, 100);
    bool order101_check = orderbook.matchOrder(order101).accepted;
    assert(order101_check == true);
    assert(orderbook.getBestBid() == 15000);
    assert(orderbook.getBestAsk() == std::nullopt);
    assert(orderbook.getOrderCount() == 1);

    Order order102(102, Side::Buy, OrderType::Limit, 15005, 50);
    bool order102_check = orderbook.matchOrder(order102).accepted;
    assert(order102_check == true);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == std::nullopt);
    assert(orderbook.getOrderCount() == 2);

    Order order103(103, Side::Sell, OrderType::Limit, 15020, 75);
    bool order103_check = orderbook.matchOrder(order103).accepted;
    assert(order103_check == true);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == 15020);
    assert(orderbook.getOrderCount() == 3);

    Order order104(104, Side::Sell, OrderType::Limit, 15010, 25);
    bool order104_check = orderbook.matchOrder(order104).accepted;
    assert(order104_check == true);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == 15010);
    assert(orderbook.getOrderCount() == 4);

    Order order105(105, Side::Buy, OrderType::Limit, 15005, 30);
    bool order105_check = orderbook.matchOrder(order105).accepted;
    assert(order105_check == true);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == 15010);
    assert(orderbook.getOrderCount() == 5);

    Order order101_duplicate(101, Side::Buy, OrderType::Limit, 14995, 30);
    bool order101_duplicate_check = orderbook.matchOrder(order101_duplicate).accepted;
    assert(order101_duplicate_check == false);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == 15010);
    assert(orderbook.getOrderCount() == 5);


    Order order107_fill(107, Side::Buy, OrderType::Limit, 15005, 30);
    order107_fill.fill(30);
    assert(order107_fill.isFilled());
    bool order107_fill_check = orderbook.matchOrder(order107_fill).accepted;
    assert(order107_fill_check == false);
    assert(orderbook.getBestBid() == 15005);
    assert(orderbook.getBestAsk() == 15010);
    assert(orderbook.getOrderCount() == 5);
}

void testOpenQuantity(Side incoming) {
    const Side opposite = incoming == Side::Buy ? Side::Sell : Side::Buy;
    OrderBook book;
    // Only the five remaining shares can cross or rest, even if the caller
    // has both filled and reduced the original order.
    Order order(1, incoming, OrderType::Limit, 100, 15);
    assert(order.fill(4) && order.reduceQuantity(5));
    assert(book.matchOrder({2, opposite, OrderType::Limit, 100, 2}).accepted);
    auto first = book.matchOrder(order);
    assert(first.accepted && first.trades.size() == 1 && first.trades[0].quantity == 2);
    assert(order.getOriginalQuantity() == 15 && order.getFilledQuantity() == 4 &&
           order.getRemainingQuantity() == 5);
    const std::vector<RestingOrder> expected{{1, incoming, 100, 3}};
    assert(book.snapshot() == expected);

    assert(book.matchOrder({3, incoming, OrderType::Limit, 100, 2}).accepted);
    assert(book.modifyOrder(1, 100, 2).accepted);  // retain priority
    auto sweep = book.matchOrder({4, opposite, OrderType::Market, 0, 3});
    assert(sweep.trades.size() == 2 && sweep.trades[0].quantity == 2 && sweep.trades[1].quantity == 1);
    assert((incoming == Side::Buy ? sweep.trades[0].buyerOrderId : sweep.trades[0].sellerOrderId) == 1);
    assert(!book.cancelOrder(1) && book.getOrderCount() == 1);

    // A new quantity is absolute and may exceed the original amount.
    constexpr int maximum = std::numeric_limits<int>::max();
    assert(book.modifyOrder(3, 100, maximum).accepted);
    auto last = book.matchOrder({5, opposite, OrderType::Market, 0, maximum});
    assert(last.accepted && last.trades.size() == 1 && last.trades[0].quantity == maximum);
    assert(book.snapshot().empty() && !book.getOrderCount());
}

void testTradeParticipants() {
    const Order buy(105, Side::Buy, OrderType::Limit, 15005, 10);
    const Order sell(101, Side::Sell, OrderType::Limit, 15000, 10);

    for (Side incoming : {Side::Buy, Side::Sell}) {
        OrderBook book;
        const bool incomingBuy = incoming == Side::Buy;
        const bool added = book.matchOrder(incomingBuy ? sell : buy).accepted;
        assert(added);

        const auto [accepted, trades] = book.matchOrder(incomingBuy ? buy : sell);
        assert(accepted);
        assert(trades.size() == 1);
        assert(trades.front().buyerOrderId == 105);
        assert(trades.front().sellerOrderId == 101);
        assert(trades.front().priceCents == (incomingBuy ? 15000 : 15005));
        assert(trades.front().quantity == 10);
        assert(book.getOrderCount() == 0);
        assert(!book.getBestBid() && !book.getBestAsk());
    }
}

void testMatchAcceptance() {
    OrderBook book;
    const auto resting = book.matchOrder({101, Side::Buy, OrderType::Limit, 15000, 10});
    assert(resting.accepted && resting.trades.empty());

    const auto duplicate = book.matchOrder({101, Side::Sell, OrderType::Market, 0, 10});
    assert(!duplicate.accepted && duplicate.trades.empty());
    assert(book.getOrderCount() == 1 && book.getBestBid() == 15000);

    const auto fill = book.matchOrder({102, Side::Sell, OrderType::Market, 0, 10});
    assert(fill.accepted && fill.trades.size() == 1);
    assert(fill.trades.front().buyerOrderId == 101 && fill.trades.front().quantity == 10);
    assert(book.getOrderCount() == 0);
}

void testMarketOrders(Side incoming) {
    OrderBook empty;
    const auto noTrades = empty.matchOrder({104, incoming, OrderType::Market, 0, 400});
    assert(noTrades.accepted && noTrades.trades.empty());
    assert(empty.getOrderCount() == 0);
    assert(!empty.getBestBid() && !empty.getBestAsk());

    const Side resting = incoming == Side::Buy ? Side::Sell : Side::Buy;
    const int priceStep = incoming == Side::Buy ? 5 : -5;
    for (int quantity : {350, 400}) {
        OrderBook book;
        book.matchOrder({103, resting, OrderType::Limit, 15000 + 2 * priceStep, 200});
        book.matchOrder({101, resting, OrderType::Limit, 15000, 100});
        book.matchOrder({102, resting, OrderType::Limit, 15000 + priceStep, 50});

        const auto [accepted, trades] = book.matchOrder({104, incoming, OrderType::Market, 0, quantity});
        assert(accepted);
        assert(trades.size() == 3);
        assert(trades[0].priceCents == 15000 && trades[0].quantity == 100);
        assert(trades[1].priceCents == 15000 + priceStep && trades[1].quantity == 50);
        assert(trades[2].priceCents == 15000 + 2 * priceStep && trades[2].quantity == 200);
        assert(book.getOrderCount() == 0);
        assert(!book.getBestBid() && !book.getBestAsk());
    }
}

void testCancellation(Side resting) {
    OrderBook book;
    const bool bids = resting == Side::Buy;
    const Side incoming = bids ? Side::Sell : Side::Buy;
    const int nextPrice = bids ? 14995 : 15005;
    book.matchOrder({101, resting, OrderType::Limit, 15000, 10});
    book.matchOrder({102, resting, OrderType::Limit, 15000, 10});
    book.matchOrder({103, resting, OrderType::Limit, 15000, 10});
    book.matchOrder({104, resting, OrderType::Limit, nextPrice, 10});

    const bool unknown = book.cancelOrder(999);
    const bool cancelled = book.cancelOrder(102);
    const bool repeated = book.cancelOrder(102);
    assert(!unknown && cancelled && !repeated);
    assert(book.getOrderCount() == 3);

    const auto [accepted, trades] = book.matchOrder({105, incoming, OrderType::Market, 0, 15});
    assert(accepted);
    assert(trades.size() == 2);
    assert((bids ? trades[0].buyerOrderId : trades[0].sellerOrderId) == 101);
    assert((bids ? trades[1].buyerOrderId : trades[1].sellerOrderId) == 103);
    assert(trades[0].quantity == 10 && trades[1].quantity == 5);

    const bool filled = book.cancelOrder(101);
    const bool partial = book.cancelOrder(103);
    assert(!filled && partial);
    assert(book.getOrderCount() == 1);
    assert((bids ? book.getBestBid() : book.getBestAsk()) == nextPrice);

    const bool last = book.cancelOrder(104);
    assert(last && book.getOrderCount() == 0);
    assert(!book.getBestBid() && !book.getBestAsk());
}

void testModificationPriority() {
    for (int quantity : {50, 100, 150}) {
        OrderBook book;
        book.matchOrder({101, Side::Buy, OrderType::Limit, 15000, 100});
        book.matchOrder({102, Side::Buy, OrderType::Limit, 15000, 100});
        const auto result = book.modifyOrder(101, 15000, quantity);
        assert(result.accepted && result.trades.empty());

        const auto [accepted, trades] = book.matchOrder({103, Side::Sell, OrderType::Market, 0, 300});
        assert(accepted);
        assert(trades.size() == 2);
        const int modifiedIndex = quantity > 100 ? 1 : 0;
        assert(trades[modifiedIndex].buyerOrderId == 101);
        assert(trades[modifiedIndex].quantity == quantity);
        assert(trades[1 - modifiedIndex].buyerOrderId == 102);
        assert(trades[1 - modifiedIndex].quantity == 100);
        assert(book.getOrderCount() == 0);
    }
}

void testModificationRequests() {
    OrderBook book;
    book.matchOrder({101, Side::Buy, OrderType::Limit, 15000, 100});
    book.matchOrder({102, Side::Sell, OrderType::Limit, 15005, 40});
    const auto unknown = book.modifyOrder(999, 15000, 10);
    const auto invalidPrice = book.modifyOrder(101, 0, 10);
    const auto invalidQuantity = book.modifyOrder(101, 15000, -1);
    assert(!unknown.accepted && !invalidPrice.accepted && !invalidQuantity.accepted);
    assert(book.getOrderCount() == 2 && book.getBestBid() == 15000);

    const auto crossed = book.modifyOrder(101, 15010, 60);
    assert(crossed.accepted && crossed.trades.size() == 1);
    const auto& trade = crossed.trades.front();
    assert(trade.buyerOrderId == 101 && trade.sellerOrderId == 102);
    assert(trade.priceCents == 15005 && trade.quantity == 40);
    assert(book.getBestBid() == 15010 && !book.getBestAsk());
    assert(book.getOrderCount() == 1);

    const auto cancelled = book.modifyOrder(101, 15010, 0);
    assert(cancelled.accepted && cancelled.trades.empty());
    assert(book.getOrderCount() == 0 && !book.getBestBid());
}

void testEventValidation() {
    assert(isValidEvent({1, EventType::Add, 101, Side::Buy, OrderType::Limit, 15000, 10}));
    assert(!isValidEvent({1, EventType::Add, 101, Side::Buy, OrderType::Limit, 0, 10}));
    assert(!isValidEvent({1, EventType::Add, 101, Side::Buy, OrderType::Limit, 15000, {}}));
    assert(!isValidEvent({1, EventType::Add, 101, Side::Buy, OrderType::Limit, 15000, 0}));
    assert(isValidEvent({1, EventType::Add, 101, Side::Sell, OrderType::Market, 0, 10}));
    assert(!isValidEvent({1, EventType::Add, 101, Side::Sell, OrderType::Market, 15000, 10}));

    assert(isValidEvent({2, EventType::Cancel, 101, {}, {}, {}, {}}));
    assert(!isValidEvent({2, EventType::Cancel, 101, {}, {}, {}, 0}));

    // Modify requires both fields. The book decides whether their values are acceptable.
    assert(isValidEvent({3, EventType::Modify, 101, {}, {}, 0, 0}));
    assert(isValidEvent({3, EventType::Modify, 101, {}, {}, 0, 10}));
    assert(!isValidEvent({3, EventType::Modify, 101, {}, {}, 15000, {}}));
    assert(!isValidEvent({3, EventType::Modify, 101, {}, {}, {}, 0}));
    assert(!isValidEvent({3, EventType::Modify, 101, Side::Buy, {}, 15000, 10}));
    assert(!isValidEvent({3, EventType::Modify, 101, {}, OrderType::Limit, 15000, 10}));
}

void testEventFields() {
    // The CSV parser must reject numeric aliases before an integer can
    // narrow to a valid side or order type.
    for (auto row : {"1,ADD,1,65536,LIMIT,10,1", "1,ADD,1,SELL,65537,0,1"}) {
        try {
            csv::parse(row);
            assert(false && "accepted an invalid tag");
        } catch (const std::invalid_argument&) {}
    }

    MatchingEngine engine;
    const auto bid = csv::parse("1,ADD,2147483647,BUY,LIMIT,120000,90000");
    assert(engine.processEvent(bid).accepted);
    auto ask = csv::parse("2,ADD,100000,SELL,LIMIT,120000,80000");
    const auto invalid = [&](Event event) {
        event.sequenceNumber = engine.lastSequence() + 1;
        assert(!isValidEvent(event));
        auto result = engine.processEvent(event);
        assert(!result.accepted && result.trades.empty());
        assert(engine.lastSequence() == event.sequenceNumber);
        assert(engine.book().getOrderCount() == 1);
    };
    for (int code : {-32768, -1, 2, 256, 32767}) {
        auto bad = ask;
        bad.side = static_cast<Side>(code);
        invalid(bad);
        bad = ask;
        bad.orderType = static_cast<OrderType>(code);
        invalid(bad);
    }
    ask.sequenceNumber = engine.lastSequence() + 1;
    const auto result = engine.processEvent(ask);
    assert(result.accepted && result.trades.size() == 1);
    const auto& trade = result.trades.front();
    assert(trade.buyerOrderId == 2147483647 && trade.sellerOrderId == 100000);
    assert(trade.priceCents == 120000 && trade.quantity == 80000);
    const auto snapshot = engine.book().snapshot();
    assert(snapshot.size() == 1 && snapshot.front().remaining == 10000);
}

void testEventDispatch() {
    MatchingEngine engine;
    const auto bid = engine.processEvent({1, EventType::Add, 101, Side::Buy, OrderType::Limit, 15000, 10});
    assert(bid.sequenceNumber == 1 && bid.accepted && bid.trades.empty());
    const auto ask = engine.processEvent({2, EventType::Add, 102, Side::Sell, OrderType::Limit, 15005, 5});
    assert(ask.accepted && ask.trades.empty());
    const auto cross = engine.processEvent({3, EventType::Modify, 101, {}, {}, 15005, 10});
    assert(cross.sequenceNumber == 3 && cross.accepted && cross.trades.size() == 1);
    assert(cross.trades.front().quantity == 5 && cross.trades.front().priceCents == 15005);
    const auto cancel = engine.processEvent({4, EventType::Cancel, 101, {}, {}, {}, {}});
    assert(cancel.sequenceNumber == 4 && cancel.accepted && cancel.trades.empty());
    const auto retry = engine.processEvent({5, EventType::Cancel, 101, {}, {}, {}, {}});
    assert(!retry.accepted && retry.trades.empty());
}

void testSequencing() {
    MatchingEngine engine;
    const Event bid{1, EventType::Add, 1, Side::Buy, OrderType::Limit, 100, 5};
    const Event sell{3, EventType::Add, 2, Side::Sell, OrderType::Market, 0, 2};
    assert(engine.processEvent(bid).accepted);
    assert(!engine.processEvent(sell).accepted);
    assert(!engine.processEvent(bid).accepted);
    assert(engine.lastSequence() == 1);
    assert(!engine.processEvent({2, EventType::Modify, 1, {}, {}, 100, {}}).accepted);
    assert(engine.lastSequence() == 2);
    auto result = engine.processEvent(sell);
    assert(result.accepted && result.trades.size() == 1);
    assert(!engine.processEvent(sell).accepted);
    assert(engine.book().snapshot().at(0).remaining == 3);
    assert(!engine.processEvent({4, EventType::Cancel, 999, {}, {}, {}, {}}).accepted);
    assert(engine.processEvent({5, EventType::Modify, 1, {}, {}, 0, 0}).accepted);
    assert(engine.book().getOrderCount() == 0);
}

void testBurstReuse() {
    OrderBook book;
    for (int pass = 0; pass < 2; ++pass) {
        for (int id = 5000; id > 0; --id) {
            auto result = book.matchOrder({id, Side::Buy, OrderType::Limit, 10, 1});
            assert(result.accepted && result.trades.empty());
        }
        auto sweep = book.matchOrder({5001, Side::Sell, OrderType::Market, 0, 5001});
        assert(sweep.accepted && sweep.trades.size() == 5000);
        for (int i = 0; i < 5000; ++i) {
            assert(sweep.trades[i].buyerOrderId == 5000-i);
            assert(sweep.trades[i].quantity == 1);
        }
        assert(book.getOrderCount() == 0 && !book.getBestBid());
    }
}

void testResultReuse() {
    MatchingEngine engine;
    EventResult out{};
    auto send = [&](Event event, bool accepted, std::size_t trades) {
        engine.processEventInto(event, out);
        assert(out.sequenceNumber == event.sequenceNumber && out.accepted == accepted);
        assert(out.trades.size() == trades);
    };
    send({1, EventType::Add, 1, Side::Buy, OrderType::Limit, 100, 3}, true, 0);
    send({2, EventType::Add, 2, Side::Sell, OrderType::Limit, 101, 4}, true, 0);
    send({3, EventType::Modify, 2, {}, {}, 100, 4}, true, 1);
    auto previous = out;
    send({3, EventType::Cancel, 2, {}, {}, {}, {}}, false, 0);
    send({4, EventType::Add, 2, Side::Buy, OrderType::Limit, 50, 1}, false, 0);
    send({5, EventType::Add, 1, Side::Buy, OrderType::Market, 0, 1}, true, 1);
    send({6, EventType::Modify, 2, {}, {}, 10, {}}, false, 0);
    assert(previous.trades.front().quantity == 3 && engine.book().getOrderCount() == 0);
}

int main() {
    testResultReuse();
    testBurstReuse();
    testSequencing();
    testEventDispatch();
    testEventFields();
    testEventValidation();
    testOrder();
    testQuantityReductions();
    testOrderBook();
    testOpenQuantity(Side::Buy);
    testOpenQuantity(Side::Sell);
    testTradeParticipants();
    testMatchAcceptance();
    testMarketOrders(Side::Buy);
    testMarketOrders(Side::Sell);
    testCancellation(Side::Buy);
    testCancellation(Side::Sell);
    testModificationPriority();
    testModificationRequests();
    return 0;
}
