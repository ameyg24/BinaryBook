# BinaryBook

A single-instrument C++20 matching engine with deterministic replay, a loopback market data simulator and an event-driven market-making backtester. Orders compete on price, then arrival order. A separate subscriber rebuilds market depth from sequenced updates and repairs gaps over TCP.

| Experiment | Baseline | Result |
| --- | ---: | ---: |
| [Peak replay memory](results/event-size/), 10M synthetic events on Apple M4 | 562.04 MB | **482.05 MB (−14.23%)** |
| [Single-threaded matching](results/reprice/), 10M synthetic events on Apple M4 | 29.90M events/s | **31.40M events/s (+5.0%)** |
| [Median p99 and p99.9 dispatch time](results/reprice/#direct-matching), same workload | 84 / 145.5 ns | 84 / 145.5 ns |
| [Requested allocation bytes](results/compact/#allocation-cost), 1M events from empty | 28,816 | **26,768 (−7.1%)** |
| [Two-thread replay](results/drain/), 1M events, single pop vs in-place SPSC | 22.66M events/s | **26.68M events/s (+17.7%)** |
| [Two-thread p99](results/pending/), 10M events, 1,024 vs 64 pending | 39.27 µs | **2.08 µs (−94.7%)** |
| [Two-thread p99.9](results/pending/), same comparison | 69.23 µs | **2.96 µs (−95.7%)** |
| [TCP replay requests](results/README.md#recovery-experiment), 10K UDP updates with loss, duplication and reordering | 276 | **112 (−59.4%)** |

The [memory experiment](results/event-size/) reduced each event from 48 to 40 bytes. Peak resident memory includes the input, verification and latency samples. Throughput moved from 31.75M to 31.65M events/s with unchanged 84 ns p99 in this comparison.

In the earlier [matching experiment](results/reprice/), moving resting orders directly between price queues beat the [cached price-level baseline](results/levels/) in all 12 direct replay pairs. The 10M-event input had 968,790 price changes and none triggered trades. On a [separate 1M-event input](results/reprice/#marketable-replacements) with 38,212 price changes that traded, the gain was 2.5%. All comparisons checked trades and final books. Allocation, queue and loopback results come from separate experiments.

The [queue latency study](results/pending/) timed the first enqueue attempt through result consumption with a saturated producer. Limiting the producer to 64 pending events reduced p99 and p99.9 in all 24 pairs on 10M events. Throughput fell from 29.61M to 29.20M events/s, retries rose 7.3% and the longest delay rose from 10.05 to 18.21 ms. Earlier backpressure can shift waiting upstream. The [earlier throughput experiment](results/drain/) compared single-pop and in-place consumption at full capacity. Neither test used sockets.

[Benchmark data and methodology](results/README.md) · [Engine](src/MatchingEngine.cpp) · [Order book](src/OrderBook.cpp) · [Reference model](bench/Replay.cpp) · [Feed simulator](net/feed.cpp) · [Backtesting](backtest/README.md)

## Run locally

Use a C++20 compiler, CMake 3.20+ and Bash on macOS or Linux. Python 3.9+ enables the study, its integration test and report generation.

```sh
bash check.sh
./build/BinaryBook examples/orders.csv
./build/feed_demo
./build/feed_demo --compare
```

The sample has two sellers at 15000 cents. An incoming buy fills both in FIFO order, sweeps the next level and rests 50 shares. Repricing another seller executes the remaining 50. The final market sell finds no liquidity.

```text
events=8 accepted=8 trades=4 resting=0
```

## Backtesting

The [market-making study](backtest/README.md) replays ten synthetic tapes under two quoting policies and eight submission delays. Across **160 trials and 16 million replayed events**, the simulator measures queue-aware fills, inventory, fee-adjusted P&L, drawdown and 1 ms markouts.

At a 100 µs order delay on the adverse tapes, moving one quote away from the market as inventory accumulated reduced median maximum drawdown by **44.5%**. Both policies still lost money in that stress test. [View the eight delays](results/backtest/adverse.svg) or [inspect every trial](results/backtest/trials.csv).

```sh
./build/book_backtest --csv examples/market.csv --trace build/sample
python3 backtest/report.py build/sample
```

Open `build/sample/report.html` for the seven-event example. Use a new directory for each trace.

## Processing rules

| Input | Behaviour |
| --- | --- |
| Limit | Trade at each resting order's price while the limit permits it. Rest the remainder. |
| Market | Consume available liquidity. Discard any remainder. |
| Modify | Set the new remaining quantity. A same-price reduction retains priority. An increase moves to the back. Repricing resubmits and may trade. Zero cancels. |
| Cancel | Remove the active ID. Reject an unknown ID. |
| Sequence | Start at 1. Each in-order request consumes its number even on rejection. Ignore duplicates and gaps without advancing. The caller must resubmit after filling a gap. |

The engine returns the input sequence number, acceptance and ordered executions. An accepted request can produce zero executions. IDs must be unique among active orders. A replacement starts a new quantity record with the same ID.

### CSV format

Use seven unquoted fields with no spaces, integer cents and whole shares. Use 0 as the market price. Leave unused fields empty. Modify requires both numeric fields, even for a cancellation. See [orders.csv](examples/orders.csv).

```csv
sequence,action,id,side,type,price,quantity
1,ADD,101,BUY,LIMIT,15000,100
2,MODIFY,101,,,15000,40
3,CANCEL,101,,,,
```

The CLI stops at a malformed CSV row or sequence discontinuity. It reports an engine rejection and continues on a well-parsed but invalid command.

## Internals

- [Replay events](results/event-size/) use 16-bit tags for side and order type. With Apple Clang 17 on arm64 this saves eight bytes per event and 8 KiB in the 1,024-slot ring. Sequence numbers, IDs, prices and quantities keep their original widths. Rebuild all C++ clients when changing layouts.
- One writer owns two ordered price maps, FIFO lists and an ID index of stable list iterators. Best quotes are constant time. Each side caches 64 price and map iterator pairs. Resting, cancellation and quantity increases use constant-time price lookup on a hit and O(log P) on a miss across P levels. ID lookup is constant time on average. A sweep visits each matched order.
- Each FIFO entry stores only the active ID, side, price and remaining shares. The public order object keeps its own original quantity and fill history.
- A price change that cannot trade moves the existing list node to the back of the new price queue. Its iterator stays valid in the ID index. A replacement at or through the best opposite quote goes through matching.
- The [ID table](include/OrderIndex.hpp) grows at 25% occupancy, retaining its peak capacity. The book separately caches up to 4,096 detached orders and 4,096 empty price nodes per side. Splicing a node between equal-allocator lists preserves iterator validity. Removing a filled or cancelled order removes its active ID. Same-price increases can move within their queue because a resting book is uncrossed.
- Call `processEvent` for an independently owned result or `processEventInto` to reuse a caller-owned trade vector. Consume or copy trades before reusing the same buffer.
- The [two-thread replay](bench/pipeline.cpp) hands off events over a bounded [single-producer, single-consumer queue](include/EventRing.hpp). Only the consumer mutates the book. It can copy one event or process an available prefix in place and release the slots together. The producer retries when full. The default CLI still dispatches directly.
- The test model uses sorted vectors and linear searches. It checks ordered trades, acceptance, book size, prices and FIFO state. Tests cover invalid inputs, retries, partial fills, cancellations and repeated 5,000-order sweeps.
- The POSIX feed demo builds a journal from one engine, then runs a publisher and a subscriber on separate threads in one process. A TCP snapshot initializes the subscriber. UDP increments replace absolute quantities by side and price, with zero deleting a level. The [subscriber](net/Recovery.hpp) applies contiguous updates immediately and buffers out-of-order arrivals within a 16-update batch. On the final sequence or an idle timeout, it requests each missing range over TCP. Tests cover all 65,536 loss patterns for one ordered batch and targeted cases with duplication and reordering.

The feed is a bounded local simulation with precomputed history and a full depth oracle. It does not expose an order gateway, durable storage or live trading connectivity.

## Reproduce the measurements

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel
ctest --test-dir build-release --output-on-failure
./build-release/book_bench 10000000 5 42 128
./build-release/book_reuse 10000000 5 42 128
./build-release/book_reuse 1000000 5 917 1024 4096
./build-release/book_allocations --reuse
./build-release/book_allocations --primed
./build-release/book_allocations --fifo
./build-release/book_pipeline 1000000
./build-release/book_pipeline 1000000 --drain 128
./build-release/book_pipeline 10000000 --drain 128 --max-pending 64
python3 -B bench/pending_report.py results/pending/first results/pending/repeat results/pending/third results/pending/fourth
python3 bench/drain_report.py results/drain/first results/drain/repeat results/drain/third results/drain/fourth
python3 bench/index_study.py --report results/event-size/first results/event-size/repeat
python3 bench/index_study.py --report results/reprice/first results/reprice/repeat
python3 bench/index_study.py --report results/levels/first results/levels/repeat
python3 bench/index_study.py --report results/compact/first results/compact/repeat
python3 bench/index_study.py --report results/index
python3 bench/report.py results/dispatch reuse
python3 bench/profile_report.py
python3 bench/recovery.py > build-release/recovery.csv
bash bench/compare.sh d826a9c HEAD
bash bench/profile.sh 4d032be c1ee4b6
```

The direct replay arguments are event count, repetitions, seed, target order count and optional ticks per side (1–14,999, default 32). Set repetitions to zero for verification only. Both shell scripts need the named revisions in local git history. They write fresh builds and raw files to temporary directories.

The pipeline defaults to comparing mutex and SPSC queues. Use `--drain N` to compare single-event and in-place SPSC consumption. Add `--max-pending K` to compare two in-place runs at the same drain limit. One permits all 1,024 slots and the other starts retrying at K pending events. Both arguments accept 1–1,024.
