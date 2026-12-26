# BinaryBook

A single-instrument C++20 matching engine with deterministic replay and a loopback market data simulator. Orders compete on price, then arrival order. A separate subscriber rebuilds market depth from sequenced updates and repairs gaps over TCP.

| Experiment | Baseline | Result |
| --- | ---: | ---: |
| [Single-threaded matching](results/README.md), 10M synthetic events on Apple M4 | 11.40M events/s | **14.03M events/s (+23.0%)** |
| [Allocation calls](results/README.md#what-changed), 1M events | 1,955,245 | **1,278,742 (−34.6%)** |
| [TCP replay requests](results/README.md#recovery-experiment), 10K UDP updates with loss, duplication and reordering | 276 | **112 (−59.4%)** |

Matching throughput measures in-memory dispatch. Separate loopback tests verify the reconstructed depth after every update. The [latency profile](results/README.md#latency-by-event-and-trade-count) breaks down p99 by operation and number of executions.

[Benchmark data and methodology](results/README.md) · [Engine](src/MatchingEngine.cpp) · [Order book](src/OrderBook.cpp) · [Reference model](bench/Replay.cpp) · [Feed simulator](net/feed.cpp)

## Run locally

Use a C++20 compiler, CMake 3.20+ and Bash on macOS or Linux. Python 3 is only needed for benchmark reports.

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

- One writer owns two ordered price maps, FIFO lists and an ID index of stable list iterators. Direct insertion is private. Best quotes are constant time. Resting and cancellation take O(log P) price lookup for P levels with average constant-time ID lookup. A sweep also visits each matched order.
- Up to 4,096 detached nodes are cached. Splicing a node between equal-allocator lists preserves iterator validity. Removing a filled or cancelled order removes its active ID. Same-price increases can move within their queue because a resting book is uncrossed.
- The test model uses sorted vectors and linear searches. It checks ordered trades, acceptance, book size, prices and FIFO state. Tests cover invalid inputs, retries, partial fills, cancellations and repeated 5,000-order sweeps.
- The POSIX feed demo builds a journal from one engine, then runs a publisher and a subscriber on separate threads in one process. A TCP snapshot initializes the subscriber. UDP increments replace absolute quantities by side and price, with zero deleting a level. The [subscriber](net/Recovery.hpp) applies contiguous updates immediately and buffers out-of-order arrivals within a 16-update batch. On the final sequence or an idle timeout, it requests each missing range over TCP. Tests cover all 65,536 loss patterns for one ordered batch and targeted cases with duplication and reordering.

The feed is a bounded local simulation with precomputed history and a full depth oracle. It does not expose an order gateway, durable storage or live trading connectivity.

## Reproduce the measurements

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel
ctest --test-dir build-release --output-on-failure
./build-release/book_bench 10000000 5 42 128
./build-release/book_allocations
python3 bench/report.py
python3 bench/profile_report.py
python3 bench/recovery.py > build-release/recovery.csv
bash bench/compare.sh 4d032be c1ee4b6
bash bench/profile.sh 4d032be c1ee4b6
```

The benchmark arguments are event count, repetitions, seed and target order count. Set repetitions to zero for verification only. Both shell scripts need the named revisions in local git history. They write fresh builds and raw files to temporary directories.
