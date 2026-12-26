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

bool Order::reduceQuantity(int newRemainingQuantity) {
    if (newRemainingQuantity >= remainingQuantity_ || newRemainingQuantity <= 0) return false;
    remainingQuantity_ = newRemainingQuantity;
    return true;
}

bool Order::fill(int quantity) {
    if (quantity <= 0 || quantity > remainingQuantity_) {
        return false;
    }
    remainingQuantity_ -= quantity;
    filledQuantity_ += quantity;
    return true;
}
