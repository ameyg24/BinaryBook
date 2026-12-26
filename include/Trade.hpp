#pragma once
struct Trade {
    int buyerOrderId;
    int sellerOrderId;
    int priceCents;
    int quantity;
    bool operator==(const Trade&) const = default;
};
