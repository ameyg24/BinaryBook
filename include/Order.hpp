#pragma once
// #include <string>

enum class Side {
    Buy,
    Sell
};

enum class OrderType {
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
    int getOrderId() const; // const here to ensure this function does not modify any existing variables
    Side getSide() const;
    OrderType getOrderType() const;
    int getFilledQuantity() const;
    bool reduceQuantity(int newRemainingQuantity);
    int getPriceCents() const;
    int getOriginalQuantity() const;
    int getRemainingQuantity() const;
    bool isFilled() const;
    bool isPartiallyFilled() const;
    bool fill(int quantity);
};