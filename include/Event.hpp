#pragma once
#include "Order.hpp"
#include <cstdint>
// #include <cstddef>
#include <optional>
enum class EventType {
    Add,
    Cancel,
    Modify
};

struct Event {
    std::uint64_t sequenceNumber;
    EventType eventType;
    int orderId;
    std::optional<Side> side;
    std::optional<OrderType> orderType;
    std::optional<int> priceCents;
    std::optional<int> quantity;
};

bool isValidEvent(const Event& event);