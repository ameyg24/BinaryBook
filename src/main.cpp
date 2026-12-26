#include "MatchingEngine.hpp"
#include "EventCsv.hpp"
#include <fstream>
#include <iostream>
#include <string>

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
            if (line == 1 && row == csv::header) continue;
            Event e = csv::parse(row);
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
