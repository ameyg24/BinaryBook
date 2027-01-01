# Limiting pending events in a two-thread replay

Capping the number of pending events at 64 in a 1,024-slot SPSC ring cut **median trial p99 from 39.27 to 2.08 µs** on 10M synthetic events. This measures time from first enqueue attempt to result consumption. Throughput fell from 29.61M to 29.20M events/s (−1.40%). A caller that values burst capacity can keep using the full queue.

## Paired results

Each arrow compares 1,024 → 64 pending events with the same in-place consumer. Each row covers 24 alternating pairs across four builds. All trials are included.

| Events · drain limit | M events/s | p50 µs | p99 µs | p99.9 µs | Lower p99 / p99.9 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1M · 128 | 30.22 → 29.95 | 35.17 → 1.40 | 38.50 → 2.00 | 55.35 → 2.83 | 24 / 24 pairs each |
| 10M · 128 | 29.61 → 29.20 | 35.38 → 1.42 | 39.27 → 2.08 | 69.23 → 2.96 | 24 / 24 pairs each |
| 1M · 32 | 28.69 → 29.20 | 40.71 → 1.42 | 44.79 → 2.10 | 82.13 → 4.00 | 24 and 23 pairs |

With a drain limit of 128, throughput was lower in 21/24 pairs on 1M and 23/24 on 10M. Across the four 10M batches, median p99 fell by 94.6–94.8% and throughput fell by 0.6–1.7%. The 32-event drain check also saw a large latency reduction. Its small throughput increase applies only to that setting.

| Profiled pass · drain 128 | 1M events | 10M events |
| --- | ---: | ---: |
| Median push retries | 102,148 → 104,855 | 1,024,934.5 → 1,099,775 |
| Median consumer releases | 7,863 → 31,397 | 78,537.5 → 314,732 |
| Median elapsed time | 38.72 → 39.50 ms | 390.36 → 401.58 ms |
| Highest trial p99.9 | 84.29 → 16.71 µs | 81.00 → 29.04 µs |
| Longest individual delay | 10.01 → 0.105 ms | 10.05 → **18.21 ms** |

On 10M events the producer retried 7.3% more often. The worst individual delay increased even as the median p99.9 fell by 95.7%. A limit on queue depth cannot guarantee a time limit.

## Why the tail changed

The producer used to retry only after filling the physical 1,024 slots. A busy producer could put almost a thousand events ahead of a new order. At 30M events/s, processing 1,000 events takes about 33 µs. The [original profile](pilot/parent.csv) showed a median near 35 µs even though the [direct engine](../reprice/) processes individual events on a nanosecond scale.

[EventRing](../../include/EventRing.hpp) now offers `tryPushBelow(event, maxPending)`. The producer counts published slots whose consumer has yet to release them, including a prefix currently borrowed by the matching thread. At the limit it refreshes its cached consumer cursor with an acquire load. If still at or above the limit, it returns false before writing. The producer in this experiment yields and retries the same event. Both paths publish each event with the same release store.

- Existing `tryPush` keeps the full physical capacity. A smaller bound starts backpressure earlier and leaves less room to absorb bursts. Ring storage stays fixed.
- The producer can lower the bound below current occupancy. Existing orders stay in FIFO order. New admission waits until occupancy falls below the bound. The API treats zero as paused and caps oversized bounds at capacity. The benchmark CLI accepts 1 through 1,024 to guarantee progress.
- The consumer releases a prefix only after processing it. A 64-event cap also limits the size of any one prefix to 64. The 32-event drain comparison keeps that ceiling below both producer limits.

## Choice of bound

The [exploratory sweep](pilot/) covered 8, 16, 32, 64, 96, 128, 192, 256 and 320 pending events with 1M commands and a drain limit of 128. In those files `control` permits 1,024 events and `drain` uses the indicated bound. At 32 pending, p99 reached 1.17 µs while throughput fell from 31.25M to 28.87M events/s. At 64 the pilot reached 2.00 µs and 30.37M versus 30.79M events/s. We chose 64 for the balance between waiting time and sustained throughput, then ran fresh comparisons. The pilot used a prototype driver and contributes no rows to the reported results.

## Measurement boundaries

Apple M4, macOS 27.0 arm64, Apple Clang 17.0.0, CMake 4.1.1 Release, C++20, `-O3 -DNDEBUG`, no thread pinning. Four builds each ran six alternating pairs per input, swapping which arm ran first. Each pair used the same binary, physical ring, in-place consumer, per-event publication, yielding retry policy and synthetic event sequence (seed 42, target depth 128, 32 ticks per side). Only the runtime producer limit changed. Each trial started with a fresh engine and queue.

The [driver](../../bench/pipeline.cpp) times thread launch through join for throughput. That includes retries, handoff, validation, matching and an ordered result digest. A separate instrumented pass records time from immediately before each event's **first push attempt** through consumption of its matching result, including retries for that event. The table reports the medians of individual trial rates and percentiles. The profile CSV includes whole-pass elapsed time and the longest individual latency. Input generation, reference verification, final snapshot and sorting are outside timing.

This is a saturated, closed-loop producer. It tries event N+1 only after publishing N. Earlier backpressure can move waiting upstream, before the next event's clock starts. These results describe the measured queue boundary. They cannot establish a latency bound for an independently paced feed, socket traffic or direct matching.

[Reference replay](../../bench/Replay.cpp) checks acceptance, ordered trades and live order counts on both dispatch APIs against a vector model, with exact FIFO snapshots every 4,096 events and at the end. Each timed and profiled trial then checks the sequential result digest, counts, volume and exact final book. The 1M tape produced 518,926 trades on 17,088,029 shares with combined digest `18075207143008045452`. The 10M tape produced 5,217,968 trades on 171,650,345 shares with digest `16858731512786516842`.

## Raw trials and reproduction

| Comparison | First | Second | Third | Fourth |
| --- | --- | --- | --- | --- |
| 1M · 128 | [CSV](first/primary.csv) | [CSV](repeat/primary.csv) | [CSV](third/primary.csv) | [CSV](fourth/primary.csv) |
| 10M · 128 | [CSV](first/long.csv) | [CSV](repeat/long.csv) | [CSV](third/long.csv) | [CSV](fourth/long.csv) |
| 1M · 32 | [CSV](first/short-drain.csv) | [CSV](repeat/short-drain.csv) | [CSV](third/short-drain.csv) | [CSV](fourth/short-drain.csv) |
| Original build, 1M | [CSV](first/parent.csv) | [CSV](repeat/parent.csv) | [CSV](third/parent.csv) | [CSV](fourth/parent.csv) |
| Current build, original mode, 1M | [CSV](first/legacy.csv) | [CSV](repeat/legacy.csv) | [CSV](third/legacy.csv) | [CSV](fourth/legacy.csv) |

The last two rows run the earlier single-pop vs in-place comparison at full capacity. Median in-place throughput was 29.95M events/s on [dd56c6a](https://github.com/ameyg24/BinaryBook/commit/dd56c6a893f6d6e14bd0b501a5e96d73c65dd31b) and 30.34M on the new binary. Single-pop medians were 25.16M and 25.19M. The admission comparison uses the full-capacity arm in the same executable to isolate the runtime limit.

Validate the published results from the repository root in Bash.

```sh
python3 -B bench/pending_report.py results/pending/{first,repeat,third,fourth}
```

To rerun, check out the revision introducing this study and run the following in Bash.

```sh
set -eu
work=$(mktemp -d)
mkdir "$work/base"
git archive dd56c6a893f6d6e14bd0b501a5e96d73c65dd31b | tar -xf - -C "$work/base"
cmake -S "$work/base" -B "$work/control" -DCMAKE_BUILD_TYPE=Release
cmake --build "$work/control" --parallel
ctest --test-dir "$work/control" --output-on-failure
for batch in first repeat third fourth; do
    cmake -S . -B "$work/build-$batch" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$work/build-$batch" --parallel
    ctest --test-dir "$work/build-$batch" --output-on-failure
done
for batch in first repeat third fourth; do
    out="$work/$batch"
    mkdir "$out"
    run="$work/build-$batch/book_pipeline"
    if [ "$batch" = first ] || [ "$batch" = third ]; then
        "$work/control/book_pipeline" 1000000 --drain 128 > "$out/parent.csv"
        "$run" 1000000 --drain 128 > "$out/legacy.csv"
    else
        "$run" 1000000 --drain 128 > "$out/legacy.csv"
        "$work/control/book_pipeline" 1000000 --drain 128 > "$out/parent.csv"
    fi
    "$run" 1000000 --drain 128 --max-pending 64 > "$out/primary.csv"
    "$run" 1000000 --drain 32 --max-pending 64 > "$out/short-drain.csv"
    "$run" 10000000 --drain 128 --max-pending 64 > "$out/long.csv"
done
python3 -B bench/pending_report.py "$work"/{first,repeat,third,fourth}
```
