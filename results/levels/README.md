# Caching live price levels

The [order book](../../include/OrderBook.hpp) now keeps 64 recent price-to-iterator entries on each side. A hit avoids a tree search for an existing FIFO. The ordered maps still own the queues and determine the best prices. Matching a new order against the opposite book still starts at the best price.

## Direct matching

The control is a fresh build of [0ebee00](https://github.com/ameyg24/BinaryBook/tree/0ebee00411ba7303fd156477e80f88158e215159) with the same replay driver as the candidate. Each row compares the medians of 12 paired runs per build. The links go to the two batches of raw trials. Depth targets the total number of open orders. Width is the number of price ticks per side.

| Synthetic workload | Depth | Width | Median M events/s, control → cache | Change | Faster pairs | p99, ns | p99.9, ns |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Reused output, 10M, seed 42 · [first](first/primary.csv) · [repeat](repeat/primary.csv) | 128 | 32 | 26.11 → **29.89** | +14.47% | 12/12 | 125 → 84 | 167 → 166 |
| Reused output, 1M, seed 917 · [first](first/deep.csv) · [repeat](repeat/deep.csv) | 1,024 | 32 | 26.61 → 30.51 | +14.66% | 12/12 | 125 → 84 | 167 → 166 |
| By value, 1M, seed 42 · [first](first/value.csv) · [repeat](repeat/value.csv) | 128 | 32 | 21.43 → 24.41 | +13.89% | 12/12 | 167 → 167 | 209 → 209 |
| Reused output, 1M, seed 1287 · [first](first/wide.csv) · [repeat](repeat/wide.csv) | 128 | 512 | 19.77 → 20.01 | +1.22% | 8/12 | 125 → 125 | 167 → 167 |
| Reused output, 1M, seed 917 · [first](first/sparse.csv) · [repeat](repeat/sparse.csv) | 1,024 | 4,096 | 16.21 → 15.99 | −1.33% | 3/12 | 167 → 167 | 208 → 209 |

At 10M events the median throughput gains were 13.45% and 15.80% in separate builds. The combined gain uses the two unrounded medians across all runs. The [earlier published measurement](../compact/) was 26.02M events/s on a different day. The 10M tape produced 5,217,968 trades for 171,650,345 shares in every run, with identical trade and final book digest `16858731512786516842`.

The timer steps by roughly 42 ns. Ten of twelve candidate runs recorded 84 ns p99 and two recorded 125 ns. The change is one tick on this workload. Differences of 1 ns at p99.9 do not establish a tail improvement.

## Trade-offs

- The [baseline profile](levels.csv) counted 311,666 insertions at existing prices, 235,602 removal lookups including repricing, and 51,487 same-price increases in 1M events at depth 128. These 598,755 operations all searched for live prices. The [latency profile](profile.csv) uses the by-value API.
- The [cache probe](hits.csv) counted hits at entry to `atOrCreate` and `existing` in a separately instrumented build. Hits divided by combined lookups were 69.7% and 74.0% for the 32-tick replays, 18.3% at 512 ticks and 3.1% at 4,096 ticks. The probe's trade and book digests matched the timed builds. The timed runs had no counters.
- The 512-tick result changed direction between batches (−0.32%, +1.57%). The 4,096-tick case slowed in both batches (−1.62%, −1.33%). With few repeated prices the book pays for cache probes and still searches the tree.
- On this ABI, `sizeof(OrderBook)` rose from 160 to 2,208 bytes, including empty books. Both builds made 214 scalar allocation calls requesting 26,768 bytes on the [first](first/allocations.csv) and [repeat](repeat/allocations.csv) 1M-event probes. The inline arrays account for the extra 2 KiB per book. The allocation counters exclude inline storage.
- The [exploratory pilots](pilots/) include a 32-entry variant (`short`), a 64-entry iterator-only variant (`sentinel`) and 64 tagged entries per side (`pilot`). The tagged version retained a price to check before dereferencing an iterator and performed well across both pilot widths. Pilot timings were excluded from the paired study.

## Correctness and measurement

Prices hash to one slot per side. A hit requires the full price to match. Collisions only evict hints. An empty queue invalidates its matching hint **before** the node can be extracted, re-keyed or erased. [Regression tests](../../tests/price_levels.cpp) exercise colliding prices, order priority, cancellation, sweeps and more distinct prices than the detached node cache can retain.

Apple M4, macOS 27.0 arm64, Apple Clang 17.0.0, CMake Release, C++20, `-O3 -DNDEBUG`. Each batch rebuilt both engines and ran six pairs in alternating order, a fresh process per trial, with no core pinning or outlier exclusions. Only the [generator](../../bench/Replay.cpp), its declaration and the [benchmark driver](../../bench/benchmark.cpp) were copied to the control for identical inputs and reporting. The default 32-tick runs match the previous tape digests.

The independent vector model checks every command before timing, including acceptance, trades, order count, uncrossed quotes and periodic full snapshots. A separate warm-up uses up to 100,000 events. Each measured replay starts empty. Throughput includes sequencing, validation, matching and consuming the result into the digest. Per-event latencies time dispatch separately in a second replay. Setup, input generation, verification, sorting, final snapshots, networking and queues are outside those timings.

## Reproduce

From the repository root, validate the published trials directly with

```sh
python3 bench/index_study.py --report results/levels/first results/levels/repeat
```

To rerun the experiment from this revision, use a clean checkout and a temporary directory for the control and all outputs.

```sh
set -eu
work=$(mktemp -d)
mkdir "$work/base"
git archive 0ebee00411ba7303fd156477e80f88158e215159 | tar -xf - -C "$work/base"
cp bench/Replay.cpp bench/benchmark.cpp "$work/base/bench/"
cp include/Replay.hpp "$work/base/include/"
for batch in first repeat; do
    control="$work/control-$batch"
    candidate="$work/candidate-$batch"
    cmake -S "$work/base" -B "$control" -DCMAKE_BUILD_TYPE=Release
    cmake -S . -B "$candidate" -DCMAKE_BUILD_TYPE=Release
    for build in "$control" "$candidate"; do
        cmake --build "$build" --parallel
        ctest --test-dir "$build" --output-on-failure
    done
    python3 bench/index_study.py "$control" "$candidate" --wide --out "$work/$batch"
done
python3 bench/index_study.py --report "$work/first" "$work/repeat"
```
