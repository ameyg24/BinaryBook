#include "MatchingEngine.hpp"
#include <array>
#include <charconv>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
template<typename T>
T number(std::string_view field) {
    T value{};
    const char* end = field.data() + field.size();
    auto [pos, error] = std::from_chars(field.data(), end, value);
    if (error != std::errc{} || pos != end) throw std::invalid_argument("invalid integer");
    return value;
}

Event parse(std::string_view row) {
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

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cout << "BinaryBook | usage: BinaryBook examples/orders.csv\n";
        return argc == 1 ? 0 : 1;
    }
    std::size_t line = 0;
    try {
        std::ifstream input(argv[1]);
        if (!input) throw std::runtime_error("cannot open file");
        MatchingEngine engine;
        std::string row;
        std::size_t accepted = 0, trades = 0;
        while (std::getline(input, row)) {
            ++line;
            if (row.ends_with('\r')) row.pop_back();
            if (line == 1 && row == "sequence,action,id,side,type,price,quantity") continue;
            Event e = parse(row);
            if (e.sequenceNumber != engine.lastSequence()+1 || e.sequenceNumber == 0)
                throw std::runtime_error("noncontiguous sequence");
            auto result = engine.processEvent(e);
            accepted += result.accepted;
            trades += result.trades.size();
            std::cout << result.sequenceNumber << (result.accepted ? " accepted" : " rejected") << '\n';
            for (auto& t : result.trades)
                std::cout << "  trade buyer=" << t.buyerOrderId << " seller=" << t.sellerOrderId
                          << " price=" << t.priceCents << " quantity=" << t.quantity << '\n';
        }
        if (input.bad() || !engine.lastSequence()) throw std::runtime_error("incomplete input");
        std::cout << "events=" << engine.lastSequence() << " accepted=" << accepted
                  << " trades=" << trades << " resting=" << engine.book().getOrderCount() << '\n';
    } catch (const std::exception& ex) {
        std::cerr << argv[1] << ':' << line << ": " << ex.what() << '\n';
        return 1;
    }
}
