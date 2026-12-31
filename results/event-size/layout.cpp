#include "EventRing.hpp"
#include <iostream>

int main() {
    std::cout << "side,order_type,optional_side,optional_order_type,event,order,resting_order,ring_1024\n"
              << sizeof(Side) << ',' << sizeof(OrderType) << ','
              << sizeof(std::optional<Side>) << ',' << sizeof(std::optional<OrderType>) << ','
              << sizeof(Event) << ',' << sizeof(Order) << ',' << sizeof(RestingOrder) << ','
              << sizeof(EventRing<1024>) << '\n';
}
