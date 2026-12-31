#pragma once
#include <cstdint>

// These tags are optional in each replay event. Keep the integer price,
// quantity and ID fields at full width.
enum class Side : std::int16_t {
    Buy,
    Sell
};

enum class OrderType : std::int16_t {
    Limit,
    Market
};

class Order {
private:
    int orderId_;
    Side side_;
    OrderType orderType_;
    int priceCents_;
    int originalQuantity_;
    int remainingQuantity_;
    int filledQuantity_;

public:
    Order(int orderId, Side side, OrderType orderType, int priceCents, int originalQuantity);
    int getOrderId() const { return orderId_; }
    Side getSide() const { return side_; }
    OrderType getOrderType() const { return orderType_; }
    int getFilledQuantity() const { return filledQuantity_; }
    bool reduceQuantity(int newRemainingQuantity);
    int getPriceCents() const { return priceCents_; }
    int getOriginalQuantity() const { return originalQuantity_; }
    int getRemainingQuantity() const { return remainingQuantity_; }
    bool isFilled() const { return remainingQuantity_ == 0; }
    bool isPartiallyFilled() const { return (filledQuantity_ > 0 && remainingQuantity_ > 0); }
    bool fill(int quantity);
};

// Only open limit quantity can rest. The public Order retains its own fill history.
struct RestingOrder {
    int id;
    Side side;
    int price;
    int remaining;
    bool operator==(const RestingOrder&) const = default;
};
