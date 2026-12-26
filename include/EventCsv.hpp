#pragma once
#include "Event.hpp"
#include <array>
#include <charconv>
#include <stdexcept>
#include <string_view>

namespace csv {
inline constexpr std::string_view header = "sequence,action,id,side,type,price,quantity";

template<typename T>
T number(std::string_view field) {
    T value{};
    const char* end = field.data() + field.size();
    auto [pos, error] = std::from_chars(field.data(), end, value);
    if (error != std::errc{} || pos != end) throw std::invalid_argument("invalid integer");
    return value;
}

inline Event parse(std::string_view row) {
    std::array<std::string_view, 7> f;
    for (auto& field : f) {
        auto sep = row.find(',');
        if ((sep == row.npos) != (&field == &f.back()))
            throw std::invalid_argument("expected seven fields");
        field = row.substr(0, sep);
        if (sep != row.npos) row.remove_prefix(sep + 1);
    }
    Event e{number<std::uint64_t>(f[0]), EventType::Add, number<int>(f[2]), {}, {}, {}, {}};
    if (f[1] == "CANCEL") e.eventType = EventType::Cancel;
    else if (f[1] == "MODIFY") e.eventType = EventType::Modify;
    else if (f[1] != "ADD") throw std::invalid_argument("unknown action");
    if (f[3] == "BUY") e.side = Side::Buy;
    else if (f[3] == "SELL") e.side = Side::Sell;
    else if (!f[3].empty()) throw std::invalid_argument("unknown side");
    if (f[4] == "LIMIT") e.orderType = OrderType::Limit;
    else if (f[4] == "MARKET") e.orderType = OrderType::Market;
    else if (!f[4].empty()) throw std::invalid_argument("unknown order type");
    if (!f[5].empty()) e.priceCents = number<int>(f[5]);
    if (!f[6].empty()) e.quantity = number<int>(f[6]);
    return e;
}
}
