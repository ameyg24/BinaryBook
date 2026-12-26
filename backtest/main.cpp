#include "Backtest.hpp"
#include "EventCsv.hpp"
#include "Replay.hpp"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
using namespace bt;
struct Options {
    Config config;
    std::optional<std::size_t> count;
    std::size_t depth{128};
    std::uint32_t seed{42};
    Time step{100};
    std::vector<Time> delays{0};
    std::string input, trace;
};
constexpr auto usage =
    "book_backtest (--events N | --csv FILE) [--strategy join|skew] [--delay-us 0,100,1000]\n"
    "  [--size 10] [--limit 50] [--fee-micros 300] [--seed 42] [--depth 128]\n"
    "  [--step-us 100] [--trace NEW_DIRECTORY]\n";

Options parseOptions(int argc, char** argv) {
    Options o;
    std::set<std::string_view> seen;
    for (int i = 1; i < argc; i += 2) {
        const std::string_view key = argv[i];
        if (!seen.insert(key).second || i + 1 == argc)
            throw std::invalid_argument("repeated or incomplete option " + std::string(key));
        std::string_view value = argv[i+1];
        if (value.empty()) throw std::invalid_argument("empty option " + std::string(key));
        if (key == "--events") o.count = csv::number<std::size_t>(value);
        else if (key == "--csv") o.input = value;
        else if (key == "--seed") o.seed = csv::number<std::uint32_t>(value);
        else if (key == "--depth") o.depth = csv::number<std::size_t>(value);
        else if (key == "--step-us") o.step = csv::number<Time>(value);
        else if (key == "--size") o.config.size = csv::number<int>(value);
        else if (key == "--limit") o.config.limit = csv::number<int>(value);
        else if (key == "--fee-micros") o.config.fee = csv::number<Money>(value);
        else if (key == "--trace") o.trace = value;
        else if (key == "--strategy" && value == "skew") o.config.strategy = Strategy::Skew;
        else if (key == "--strategy" && value == "join") o.config.strategy = Strategy::Join;
        else if (key == "--delay-us") {
            o.delays.clear();
            std::set<Time> unique;
            for (;;) {
                auto sep = value.find(',');
                auto delay = csv::number<Time>(value.substr(0, sep));
                if (delay < 0 || !unique.insert(delay).second)
                    throw std::invalid_argument("delays must be unique and nonnegative");
                o.delays.push_back(delay);
                if (sep == value.npos) break;
                value.remove_prefix(sep + 1);
            }
        } else throw std::invalid_argument("invalid option or value for " + std::string(key));
    }
    if (o.count.has_value() == !o.input.empty() || (o.count && (!*o.count || *o.count > 10000000)) ||
        !o.depth || o.depth > 10000 || o.step <= 0 || o.step > 1000000000 ||
        (!o.input.empty() && (seen.contains("--seed") || seen.contains("--depth"))) ||
        (!o.trace.empty() && o.delays.size() != 1))
        throw std::invalid_argument(usage);
    return o;
}

std::vector<Tick> loadTape(const Options& o) {
    if (!o.input.empty()) {
        std::ifstream in(o.input);
        if (!in) throw std::runtime_error("cannot open " + o.input);
        return readCsv(in, o.step);
    }
    auto events = generateEvents(*o.count, o.seed, o.depth);
    std::mt19937 clock(o.seed ^ 0x9e3779b9u);
    std::vector<Tick> tape;
    tape.reserve(events.size());
    Time time = 0;
    for (auto& e : events) {
        if (!tape.empty()) time += 1 + clock() % (2 * o.step - 1);
        tape.push_back({time, e});
    }
    return tape;
}

void report(std::ostream& out, const Options& o, const std::vector<Tick>& tape, const Stats& s) {
    const auto& c = o.config;
    const auto& a = s.final;
    out << (o.count ? "synthetic" : "csv") << ',';
    if (o.count) out << o.seed << ',' << o.depth;
    else out << ',';
    out << ',' << tape.size() << ',' << tape.back().time - tape.front().time << ','
        << (c.strategy == Strategy::Join ? "join" : "skew") << ',' << c.delay << ',' << c.size
        << ',' << c.limit << ',' << c.fee << ',' << s.orders << ',' << s.cancels << ',' << s.blocked
        << ',' << s.missed << ',' << s.pending << ',' << s.staleMarks << ',' << s.posted << ','
        << s.fills << ',' << s.shares << ',' << std::fixed << std::setprecision(6);
    if (s.posted) out << 100.0 * s.shares / s.posted;
    out << ',' << a.position << ',' << s.peakPosition << ',' << a.cash << ',' << a.realized
        << ',' << a.unrealized << ',' << a.fees << ',' << a.equity << ',' << s.maxDrawdown
        << ',' << s.markedShares << ',';
    if (s.markedShares) out << double(s.markoutSum) / s.markedShares;
    out << '\n';
}
}

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << usage;
        return 0;
    }
    auto opts = parseOptions(argc, argv);
    const auto tape = loadTape(opts);
    std::ofstream equity, fills, summary;
    Trace trace{};
    constexpr auto header =
        "source,seed,depth,events,duration_us,strategy,delay_us,size,limit,fee_micros,"
        "quotes,cancels,post_only_blocks,missing_external_ids,pending,stale_marks,posted_shares,"
        "fills,filled_shares,fill_pct,position,peak_abs_position,cash_micro,realized_gross_micro,"
        "unrealized_micro,fees_micro,equity_micro,max_drawdown_micro,marked_shares,markout_1ms_micro\n";
    if (!opts.trace.empty()) {
        std::filesystem::path dir(opts.trace);
        if (!std::filesystem::create_directories(dir))
            throw std::invalid_argument("--trace requires a new directory");
        auto open = [&](std::ofstream& file, const char* name) {
            file.exceptions(std::ios::failbit | std::ios::badbit);
            file.open(dir / name);
        };
        open(equity, "equity.csv");
        open(fills, "fills.csv");
        open(summary, "summary.csv");
        trace = {&equity, &fills};
    }
    std::cout << header;
    for (auto delay : opts.delays) {
        opts.config.delay = delay;
        auto stats = simulate(tape, opts.config, trace);
        if (trace.equity) {
            equity.close();
            fills.close();
            summary << header;
            report(summary, opts, tape, stats);
            summary.close();
        }
        report(std::cout, opts, tape, stats);
    }
} catch (const std::exception& e) {
    std::cerr << "backtest failed: " << e.what() << '\n';
    return 1;
}
