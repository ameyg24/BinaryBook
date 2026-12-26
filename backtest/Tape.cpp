#include "Backtest.hpp"
#include "EventCsv.hpp"
#include <istream>
#include <limits>
#include <stdexcept>
#include <string>

namespace bt {
std::vector<Tick> readCsv(std::istream& input, Time step) {
    if (step <= 0) throw std::invalid_argument("step must be positive");
    std::vector<Tick> tape;
    std::string row;
    bool timed = false;
    std::size_t line = 0;
    while (std::getline(input, row)) {
        ++line;
        if (row.ends_with('\r')) row.pop_back();
        if (line == 1) {
            if (row == csv::header) continue;
            if (row == "time_us," + std::string(csv::header)) {
                timed = true;
                continue;
            }
        }
        try {
            std::string_view fields(row);
            Time time{};
            if (timed) {
                auto comma = fields.find(',');
                if (comma == fields.npos) throw std::invalid_argument("missing timestamp");
                time = csv::number<Time>(fields.substr(0, comma));
                fields.remove_prefix(comma + 1);
            } else if (!tape.empty()) {
                if (tape.back().time > std::numeric_limits<Time>::max() - step)
                    throw std::invalid_argument("timestamp overflow");
                time = tape.back().time + step;
            }
            if (time < 0 || (!tape.empty() && time < tape.back().time))
                throw std::invalid_argument("timestamps must be nonnegative and nondecreasing");
            auto event = csv::parse(fields);
            if (event.sequenceNumber != tape.size() + 1)
                throw std::invalid_argument("noncontiguous sequence");
            tape.push_back({time, event});
        } catch (const std::invalid_argument& error) {
            throw std::invalid_argument("CSV line " + std::to_string(line) + " " + error.what());
        }
    }
    if (input.bad()) throw std::runtime_error("CSV read failure");
    if (tape.empty()) throw std::invalid_argument("empty CSV");
    return tape;
}
}
