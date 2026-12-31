# Moving orders between price queues

On the main 10M-event replay, [968,790 of 1,999,310 modifications](workloads.csv) changed the price without trading. Previously each one cancelled the old order, removed its ID, ran matching and restored the ID. The [new path](../../src/OrderBook.cpp) checks the best opposite quote first. If the replacement cannot trade, a single list splice moves the order to the end of its new FIFO and leaves the existing ID lookup valid. The engine sets the new remaining quantity and retires an empty source level.

A bid at or above the best ask, or an ask at or below the best bid, still goes through cancellation and matching. [Regression tests](../../tests/price_levels.cpp) check both sides against a sorted-vector model after every event, including moves between occupied levels, duplicate IDs, cancellation after a move, partial fills and an empty opposite book.

## Direct matching

The baseline is [5540f97](https://github.com/ameyg24/BinaryBook/tree/5540f9780954a97d2a89b03b8edfbef305f15933). Each row pools two independent builds of each revision with six alternating pairs per build. The percentage compares unrounded median rates. The next column shows the median of the 12 individual paired changes, which is less sensitive to shifts in machine speed between batches.

| Synthetic replay · raw trials | Target orders | Ticks/side | Median M events/s | Change | Median paired change | Faster pairs | p99 ns | p99.9 ns |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10M, seed 42 · [first](first/primary.csv) · [repeat](repeat/primary.csv) | 128 | 32 | 29.90 → **31.40** | +5.01% | +4.47% | 12/12 | 84 → 84 | 145.5 → 145.5 |
| 1M, seed 917 · [first](first/deep.csv) · [repeat](repeat/deep.csv) | 1,024 | 32 | 27.33 → 30.51 | +11.63% | +5.56% | 11/12 | 125 → 104.5 | 167 → 166.5 |
| 1M by value, seed 42 · [first](first/value.csv) · [repeat](repeat/value.csv) | 128 | 32 | 24.20 → 25.23 | +4.26% | +3.59% | 11/12 | 167 → 167 | 209 → 209 |
| 1M, seed 1287 · [first](first/wide.csv) · [repeat](repeat/wide.csv) | 128 | 512 | 18.46 → 20.20 | +9.42% | +5.01% | 10/12 | 145.5 → 125 | 208 → 167 |
| 1M, seed 917 · [first](first/sparse.csv) · [repeat](repeat/sparse.csv) | 1,024 | 4,096 | 15.14 → 16.22 | +7.15% | +4.31% | 12/12 | 167 → 146 | 250 → 208.5 |

In the 10M trials the two batches gained 5.66% and 3.41% separately. All runs produced 5,217,968 trades for 171,650,345 shares and the same ordered result and final book digest `16858731512786516842`. The earlier [price-level cache study](../levels/) measured 29.89M events/s on a different day. The baseline above was rebuilt and measured alongside the change.

## Marketable replacements

None of the five standard inputs generated a trade from repricing. A [supplementary driver](mixed.py) draws replacement prices on either side of the midpoint while retaining the original order's side. It changes only the generator in a temporary copy and feeds both builds the same events. The reference model still constructs and validates the input. This is a separate comparison because trades also change subsequent book depth and event mix.

The [1M-event sample](mixed/workload.csv) at seed 42, depth 128 and 32 ticks per side had 101,429 same-price changes, 60,016 passive price changes and 38,212 price changes that traded. Across [six pairs](mixed/primary.csv) and [six more after rebuilding](mixed-repeat/primary.csv), median throughput rose **28.81M → 29.54M events/s** (+2.53%, 10/12 faster, median paired gain 2.44%). Median p99 and p99.9 stayed at 125 ns and 166 ns. All runs had 604,885 trades and digest `5563034999407614334`.

## Limits and measurement

- Repricing that trades pays an extra best-quote check before the existing matching path. A move to a new price can briefly require an extra map node because the destination is prepared before the source is retired. The separate 1M replay from empty measured 214 scalar allocation calls requesting 26,768 bytes in both versions ([first](first/allocations.csv), [repeat](repeat/allocations.csv)). These counters do not measure peak memory.
- Apple M4 MacBook Air, macOS 27.0 arm64, Apple Clang 17.0.0, C++20, CMake 4.1 Release (`-O3 -DNDEBUG`). No core pinning or frequency control. All trials are retained, including a slow 10M pair at 13.12M and 14.64M events/s. The [pilots](pilots/) and untimed [classification](profile.cpp) are excluded.
- Each [benchmark](../../bench/benchmark.cpp) runs in a fresh process. It verifies both result APIs against the [reference](../../bench/Replay.cpp) before timing, including every trade and snapshots every 4,096 events and at the end. The 100K warm-up uses a separate engine. Each timed run starts empty and reuses the result vector except in the by-value row. Throughput includes event dispatch and consuming the results. Input generation, verification, final snapshots, threading and networking are outside the timer.
- Per-call latency comes from a separate pass around dispatch. Columns show medians of run percentiles. The timer advances in roughly 42 ns steps, so half ticks can occur when averaging two middle observations. The slowest 10M p99 was 166 ns for the control and 167 ns for the candidate. Neither tail metric shows a reliable gain on the main input.

## Reproduce

From the repository root, check the raw trials and summaries.

```sh
python3 bench/index_study.py --report results/reprice/first results/reprice/repeat
python3 -B results/reprice/mixed.py --report results/reprice/mixed results/reprice/mixed-repeat
```

To repeat the measurements, check out the revision that introduced this study. Use the same compiler for CMake and the standalone drivers.

```sh
set -eu
work=$(mktemp -d)
mkdir "$work/base"
git archive 5540f9780954a97d2a89b03b8edfbef305f15933 | tar -xf - -C "$work/base"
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
for batch in first repeat; do
    python3 -B results/reprice/mixed.py "$work/control-$batch" "$work/candidate-$batch" "$work/mixed-$batch"
done
python3 bench/index_study.py --report "$work/first" "$work/repeat"
python3 -B results/reprice/mixed.py --report "$work/mixed-first" "$work/mixed-repeat"
for build in "$work/control-first" "$work/candidate-first"; do
    c++ -O3 -DNDEBUG -std=c++20 -Iinclude -Ibench results/reprice/profile.cpp \
        "$build/libreplay.a" "$build/libbook.a" -o "$build/classify"
    "$build/classify" > "$build/workloads.csv"
    cmp results/reprice/workloads.csv "$build/workloads.csv"
done
```
