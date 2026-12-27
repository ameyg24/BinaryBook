# Compact resting orders

A resting limit order needs its ID, side, price and open quantity. The queue previously kept the entire submitted order, including type, original quantity and cumulative fills. The [matching loop](../../src/OrderBook.cpp) now stores the four fields from the existing `RestingOrder` snapshot type and subtracts the executed quantity from the two open balances. The public `Order` class retains its original checks and history. Event validation still runs before dispatch. The book keeps no per-order fill history beyond the trades it emits.

## Direct matching

The control is [c379047](https://github.com/ameyg24/BinaryBook/tree/c379047). Both builds used an Apple M4 on macOS 27.0 arm64 with Apple Clang 17, C++20 and Release flags `-O3 -DNDEBUG`. Each workload ran in two batches of six pairs, reversing order on alternate pairs. Each trial ran in a separate process, without CPU pinning. The candidate was rebuilt in a fresh directory for the second batch. All trials, including outliers, contribute to the medians.

| Workload and raw trials | Median M events/s, control → compact | Change | Faster pairs | p99, ns | p99.9, ns |
| --- | ---: | ---: | ---: | ---: | ---: |
| Reused output, 10M, seed 42, target 128 · [first](first/primary.csv) · [repeat](repeat/primary.csv) | 25.09 → **26.02** | +3.72% | 11/12 | 125 → 125 | 167 → 167 |
| Reused output, 1M, seed 917, target 1024 · [first](first/deep.csv) · [repeat](repeat/deep.csv) | 25.29 → 26.58 | +5.09% | 12/12 | 125 → 125 | 167 → 167 |
| By value, 1M, seed 42, target 128 · [first](first/value.csv) · [repeat](repeat/value.csv) | 20.48 → 21.45 | +4.71% | 10/12 | 167 → 167 | 250 → 209 |

The primary comparison improved by 3.71% in the first batch and 3.55% in the repeat. The pooled change is the ratio of the two unrounded medians across all twelve trials per build. The previous published 24.74M events/s was measured on a different day. The comparison above uses the newly measured control. Clock readings advance in roughly 42 ns steps. The by-value p99.9 shift is about one step and the reusable path showed no tail change.

The [benchmark](../../bench/benchmark.cpp) warms a separate engine with 100,000 events. Each measured pass starts empty. Throughput includes dispatch and consuming the ordered results into a digest. A separate pass times individual dispatches. Input generation, verification, final snapshot hashing, network I/O and thread handoff are outside the timers. No claims here apply to the SPSC queue or UDP recovery.

Every primary run accepted 10M commands, emitted 5,217,968 trades for 171,650,345 shares and produced digest `16858731512786516842` including the final FIFO state. Both result interfaces also matched the [independent model](../../bench/Replay.cpp) trade by trade, with complete queue comparisons every 4,096 events and at the end. [Targeted tests](../../tests/smoke.cpp) cover previously reduced and partially filled inputs on each side, caller state, FIFO priority, and an increase to the maximum signed quantity. The 160 synthetic backtests also reproduced their published CSVs and charts.

## Allocation cost

The [first](first/allocations.csv) and [repeat](repeat/allocations.csv) batches each included four pairs of 1M-event allocation probes, seed 42, target 128, reusable output, starting empty. Scalar `operator new` calls stayed at 214. Cumulative requested bytes fell from 28,816 to 26,768 (−7.1%) in every pair. The counters exclude aligned allocations and direct C allocations. They measure requested bytes, which differ from allocator overhead and peak resident memory.

The [FIFO probe](../../bench/allocations.cpp) isolates the source of the difference. It opens a single price level with 2,049 one-share orders, after which the current ID table can hold a total of 4,096. During the next 2,047 additions there is no table growth or price-level creation. A market sell then verifies all 4,096 trades in order and an empty book. Each of four fresh books per build requested one allocation per measured order.

| Build | Measured adds | Requested bytes | Bytes per new FIFO node |
| --- | ---: | ---: | ---: |
| [Control](control-fifo.csv) | 2,047 | 98,256 | 48 |
| [Compact](candidate-fifo.csv) | 2,047 | 65,504 | 32 |

Node size depends on the standard library and ABI. The ID index still retains peak capacity, and the order cache still retains up to 4,096 detached nodes. Applications needing full order history must retain the original events and trade records.

## Investigation and reproduction

The [initial by-value profile](profile.csv) isolated 54,069 adds with four or more fills, accounting for 256,214 of the 518,926 trades. The [queue-only pilot](pilot-candidate.csv) gave little speed separation from the [control](pilot-control.csv). The [final pilot](pilot-compact.csv) also passed validated order fields directly to matching, avoiding construction of a full temporary order for each add or reprice. One pilot pass had a 667 ns p99.9. These exploratory runs are excluded from the paired comparison. The [first](first/profiles_repeat.csv) and [second](repeat/profiles_repeat.csv) batches retain the follow-up profiles by trade count.

From the repository root, the following command validates both sets of raw results and pools the observations.

```sh
python3 bench/index_study.py --report results/compact/first results/compact/repeat
```

For a fresh comparison, use a clean checkout of this revision. Both FIFO probes use this revision's allocation driver compiled against the respective engine and headers.

```sh
set -eu
work=$(mktemp -d)
mkdir "$work/base"
git archive c379047 | tar -xf - -C "$work/base"
cmake -S "$work/base" -B "$work/control" -DCMAKE_BUILD_TYPE=Release
cmake --build "$work/control" --parallel
ctest --test-dir "$work/control" --output-on-failure
for batch in first repeat; do
    build="$work/build-$batch"
    cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$build" --parallel
    ctest --test-dir "$build" --output-on-failure
    python3 bench/index_study.py "$work/control" "$build" --out "$work/$batch"
done
python3 bench/index_study.py --report "$work/first" "$work/repeat"
c++ -O3 -DNDEBUG -std=c++20 -I"$work/base/include" bench/allocations.cpp \
    "$work/control/libreplay.a" "$work/control/libbook.a" -o "$work/control-probe"
"$work/control-probe" --fifo
"$work/build-repeat/book_allocations" --fifo
```
