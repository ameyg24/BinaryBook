#pragma once
// Later, represent one execution between two orders.
struct Trade{
    int buyerOrderId;
    int sellerOrderId;
    int priceCents;
    int quantity;
};