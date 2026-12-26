# Market-making replay

How much does a quote lose when prices move against it after a fill? This experiment compares two passive quoting policies under the same order flow, inventory cap, fees and submission delays. It runs entirely offline. All published tapes and executions are synthetic.

## Reproduce the experiment

From the repository root, use CMake 3.20+, a C++20 compiler and Python 3.9+ with its standard library. Use a fresh output directory for each run.

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel
ctest --test-dir build-release --output-on-failure
python3 backtest/study.py --out build-release/study
python3 backtest/report.py build-release/study
```

Open `build-release/study/report.html` locally. The report has a delay comparison for each scenario and a sampled path showing inventory, net P&L and drawdown. [All runs](../results/backtest/trials.csv), [medians](../results/backtest/medians.csv) and [sampled paths](../results/backtest/paths.csv) are available separately. Release CI reruns the full study and compares these files and both summary charts byte for byte.

## What changed at 100 µs?

The **join** strategy posts at the reference best bid and ask. The **skew** strategy moves the bid one cent lower when long and the ask one cent higher when short. This makes an additional fill on the same side less attractive to incoming orders and earns a better price if that quote still fills.

Each entry below is a median across five seeds. Drawdown is the largest peak-to-trough loss within one run. A negative markout means the market moved against the filled quote.

| Synthetic flow | Policy | Net P&L | Max drawdown | Shares filled / posted | 1 ms markout per share |
| --- | --- | ---: | ---: | ---: | ---: |
| Stationary | Join | $5,892.62 | $8.75 | 36.24% | +5.16¢ |
| Stationary | Skew | $6,018.24 | $8.75 | 32.75% | +5.39¢ |
| Adverse | Join | −$1,319.94 | $1,323.69 | 27.93% | −0.98¢ |
| Adverse | Skew | −$727.01 | $734.64 | 27.93% | −0.52¢ |

On the adverse tapes at this delay, skew reduced drawdown in all five paired runs. Median maximum drawdown fell **44.5%** relative to join, calculated from the two unrounded medians. Both strategies lost money. The stationary scenario had no change in median drawdown. This comparison describes a particular stress test. Five seeds offer limited evidence about performance on other flows.

![Adverse selection across eight submission delays](../results/backtest/adverse.svg)

[View the stationary comparison](../results/backtest/stationary.svg)

### Design and limitations

- **Matched inputs.** Two scenarios × five seeds (42, 917, 2027, 1234, 4099) × two policies × eight order delays (0, 10, 50, 100, 500, 1,000, 5,000, 10,000 µs). Ten 100,000-event input tapes yield 16 million event replays across 160 trials. Each starts flat with zero cash, ten-share quotes, a 50-share absolute position limit and $0.0003 per executed share.
- **Stationary flow.** The [benchmark generator](../bench/Replay.cpp) targets depth 128 with limit prices up to 32 cents from $150, plus market orders, crossing limits, cancels and modifications. Interarrival times range from 1 to 199 µs by default. A fixed price center makes passive quoting unusually favorable.
- **Adverse flow.** Each [four-event cycle](study.py) posts ten shares on each side one cent from the midpoint, sweeps 11–20 shares in one direction, then cancels the other side. The next midpoint moves three cents in the sweep direction with probability 75% and reverses one cent otherwise. The generator deliberately creates adverse selection.
- **Fixed order flow.** A reference book prices the strategy using external events alone. A second book matches the same events with strategy orders in their actual FIFO positions. A simulated fill can change which orders survive. An external modification or cancellation that can no longer find its target increments `missing_external_ids`. External traders never change behavior in response. Long delays can change the mix of fills dramatically, including reversing simulated profitability.
- **Timing.** The strategy observes the reference book immediately after each update. It sends a target bid and ask with a fixed one-way delay, including withdrawals. Older requests due at the next event time arrive first. Zero-delay requests arrive after their triggering event. Equal-time external events keep file order. A live quote can fill while a cancellation is in flight. Outstanding requests at the last timestamp are counted without extending the tape.
- **Execution.** Changed quotes are canceled and replaced. Unchanged quotes retain priority and any remaining size. Replenishment waits for full depletion. The venue caps size using inventory at arrival and blocks marketable quotes. A one-sided reference book requests withdrawal of both quotes. There is no modeled feed delay, exchange processing jitter, borrowing cost or terminal liquidation.

## Inspect a single replay

```sh
./build-release/book_backtest --csv examples/market.csv --trace build-release/sample
python3 backtest/report.py build-release/sample

./build-release/book_backtest --events 100000 --seed 42 --depth 128 \
  --strategy skew --size 10 --limit 50 --fee-micros 300 \
  --delay-us 0,10,50,100,500,1000,5000,10000
```

The executable writes a CSV summary per delay to stdout. For one delay, `--trace` also writes `summary.csv`, `fills.csv` and `equity.csv` to a new directory. The [seven-event example](../examples/market.csv) first trades seven shares ahead of the strategy. The next sell consumes the remaining three ahead and fills five quoted shares at $99.99. Selling those five at $100.01 realizes $0.10 gross. Ten executed shares cost $0.003 in fees, leaving **$0.097 net**. The maximum drawdown was $0.025.

Use the [standard CSV format](../README.md#csv-format) with `--step-us` for fixed spacing (default 100 µs), or include the following header for explicit timestamps.

```csv
time_us,sequence,action,id,side,type,price,quantity
0,1,ADD,1,BUY,LIMIT,9999,10
10,2,ADD,2,SELL,LIMIT,10001,10
```

Timestamps must be nonnegative and nondecreasing. Sequences start at one and increment by one. External order IDs must be positive and unique across all adds, including after cancellation. The strategy reserves negative IDs. A rejected external command in the reference book stops replay. Prices use integer cents. Quantities are whole shares.

## Accounting and verification

- The [ledger](Ledger.cpp) records signed inventory and money in integer millionths of a dollar. Each fill updates cash and closes the oldest opposite lots first. After every event the engine checks `cash + inventory × midpoint = gross realized P&L + unrealized P&L − fees`. The high-water mark starts at zero.
- The last two-sided reference midpoint carries forward during one-sided intervals. `stale_marks` counts all updates without a two-sided market, including startup. Before the first midpoint the strategy stays flat.
- `fill_pct` divides executed shares by all posted shares, including canceled and outstanding shares. The 1 ms markout is the share-weighted signed difference between the reference midpoint at or before fill time + 1 ms and the execution price. Buys have positive sign and sells negative. Fees are excluded from markout. Incomplete horizons are excluded from `marked_shares`. An undefined ratio produces an empty CSV field.
- [C++ tests](../tests/backtest.cpp) cover partial fills, reversals, fees, delayed cancellation, inventory caps, equal timestamps, prefix consistency and invalid inputs. [Python](study.py) independently rebuilds cash, inventory, reference marks, P&L, drawdown and markouts from the two preselected join traces at seed 42 and 100 µs. It checks all 200,000 events before sampling paths for display. These two audit replays are excluded from the 160 trials.
