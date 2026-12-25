#include "Order.hpp"
#include <stdexcept>
Order::Order(int orderId, Side side, OrderType orderType, int priceCents, int originalQuantity) 
    :orderId_(orderId), 
    side_(side), 
    orderType_(orderType), 
    priceCents_(priceCents), 
    originalQuantity_(originalQuantity), 
    remainingQuantity_(originalQuantity),
    filledQuantity_(0)
{
    if (originalQuantity_ <= 0) {
        throw std::invalid_argument("Quantity must be positive");
    }
    if (priceCents_ <= 0 && orderType_ == OrderType::Limit) {
        throw std::invalid_argument("Limit Order Price must be positive");
    }
    if (priceCents_ < 0) {
        throw std::invalid_argument("Market Order Price cannot be negative");
    }
}

int Order::getOrderId() const {
    return orderId_;
}

Side Order::getSide() const {
    return side_;
}

OrderType Order::getOrderType() const {
    return orderType_;
}

int Order::getFilledQuantity() const {
    return filledQuantity_;
}

bool Order::reduceQuantity(int newRemainingQuantity) {
    if (newRemainingQuantity >= remainingQuantity_ || newRemainingQuantity <= 0) return false;
    remainingQuantity_ = newRemainingQuantity;
    return true;
}

int Order::getPriceCents() const {
    return priceCents_;
}

int Order::getOriginalQuantity() const {
    return originalQuantity_;
}
    
int Order::getRemainingQuantity() const {
    return remainingQuantity_;
}

bool Order::isFilled() const {
    return remainingQuantity_ == 0;
}

bool Order::isPartiallyFilled() const {
    return (filledQuantity_ > 0 && remainingQuantity_ > 0);
}

bool Order::fill(int quantity) {
    if (quantity <= 0 || quantity > remainingQuantity_) {
        return false;
    }
    remainingQuantity_ -= quantity;
    filledQuantity_ += quantity;
    return true;
}
