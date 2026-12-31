# Replay memory and event size

A 10M-event replay stores the entire input before dispatch. On the measured build each [event](../../include/Event.hpp) occupied 48 bytes, including eight bytes each for the optional side and order type. Both fields have two named values. Using [signed 16-bit tags](../../include/Order.hpp) cuts the two optionals to four bytes each. The same 10M inputs then need 400 MB of element storage instead of 480 MB. MB here means 1,000,000 bytes.

| Object · bytes on Apple arm64 | [Control](control-layout.csv) | [16-bit tags](candidate-layout.csv) |
| --- | ---: | ---: |
| Event | 48 | 40 |
| 1,024-slot SPSC ring including cursor storage | 49,408 | 41,216 |
| Submitted order | 28 | 24 |
| Resting order | 16 | 16 |

The [layout probe](layout.cpp) uses `sizeof`. Padding, alignment and `std::optional` layout depend on the toolchain. [One-byte tags](pilots/byte-layout.csv) also produced a 40-byte event on this ABI. Keeping 16 bits lets validation distinguish codes like 256 from zero without increasing event size.

The change affects C++ binary layout. Rebuild all clients. Range-check raw integers before casting to either enum, since out-of-range casts can truncate. The [CSV reader](../../include/EventCsv.hpp) checks text labels directly. The feed uses its own encoding.

## Direct replay

Both revisions used Apple Clang 17.0.0, C++20, CMake 4.1.1 Release (`-O3 -DNDEBUG`) on an Apple M4 MacBook Air running macOS 27.0 arm64 with no core pinning. Each batch rebuilt [25ccc2a](https://github.com/ameyg24/BinaryBook/tree/25ccc2a99bdcfc550aaec66f9ff9c569e60c8c62) and the candidate. Each input ran in six alternating pairs per batch. Every trial launched a fresh process. The table compares pooled medians from 12 runs per build variant.

The [study runner](../../bench/index_study.py) records the maximum resident set size (RSS) reported in bytes by macOS `time -l`. This is a whole-process peak. It includes the generated events, verification, the latency sample vector and other resident pages. The throughput timer covers dispatch and result consumption alone. The [benchmark](../../bench/benchmark.cpp) uses a 100K-event warm-up, a fresh engine for each pass and a separate latency pass. It reuses the result vector except in the by-value row. Latencies are medians of run percentiles at roughly 42 ns timer granularity.

| Workload · first and repeat raw trials | Depth | Ticks/side | Peak RSS, MB | Change | M events/s | p99 ns | p99.9 ns |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10M, seed 42 · [first](first/primary.csv) · [repeat](repeat/primary.csv) | 128 | 32 | **562.04 → 482.05** | −14.23% | 31.75 → 31.65 | 84 → 84 | 125 → 125 |
| 1M, seed 917 · [first](first/deep.csv) · [repeat](repeat/deep.csv) | 1,024 | 32 | 58.43 → 50.44 | −13.68% | 32.07 → 32.38 | 84 → 84 | 145.5 → 166 |
| 1M by value, seed 42 · [first](first/value.csv) · [repeat](repeat/value.csv) | 128 | 32 | 58.02 → 50.02 | −13.78% | 25.37 → 25.44 | 167 → 167 | 209 → 209 |
| 1M, seed 1287 · [first](first/wide.csv) · [repeat](repeat/wide.csv) | 128 | 512 | 58.07 → 50.09 | −13.74% | 20.96 → 21.16 | 125 → 125 | 167 → 167 |
| 1M, seed 917 · [first](first/sparse.csv) · [repeat](repeat/sparse.csv) | 1,024 | 4,096 | 58.63 → 50.59 | −13.71% | 16.76 → 16.87 | 125 → 125 | 187.5 → 167 |

Peak RSS fell in all 60 pairs. On 10M events the median fell from 562,036,736 to 482,050,048 bytes. Throughput changed by −0.90% in the first batch and +0.81% in the second (−0.31% pooled). This supports a memory saving. There is no consistent speedup. Separate allocation trials ([first](first/allocations.csv), [repeat](repeat/allocations.csv)) counted 214 scalar allocations requesting 26,768 bytes in both builds during 1M events from an empty book. They exclude input storage.

## Two-thread check

The [queue runner](queue.py) also tested the smaller ring on 1M events, seed 42, depth 128. Each build used two fresh processes per batch, reversing order for the second pair. Each process ran six trials per consumer. All [first](first/queue/) and [repeat](repeat/queue/) results matched sequential replay including the final book. The table gives medians across 24 trials per consumer per version. Latency covers the first enqueue attempt through result production in separate profiled passes. This test used no sockets.

| Consumer | M events/s | p99 µs | p99.9 µs | Full-queue retries |
| --- | ---: | ---: | ---: | ---: |
| Copy one event | 25.50 → 25.20 | 51.67 → 52.13 | 88.27 → 80.17 | 94,722 → 100,737 |
| Process up to 128 in place | 29.95 → 29.99 | 39.67 → 39.38 | 62.63 → 67.04 | 142,674.5 → 135,308.5 |

The in-place consumer's median p99.9 increased by 4.42 µs while its median throughput changed by 0.13%. Both 1M batches showed higher p99.9 at this setting. The layout saves 8 KiB in the ring.

To check that tail increase, we reran the same comparison with 10M events per trial ([first](first/long/), [repeat](repeat/long/)). The direction changed for the in-place consumer. These results give no consistent queue latency advantage across the two input lengths.

| 10M follow-up | M events/s | p99 µs | p99.9 µs | Full-queue retries |
| --- | ---: | ---: | ---: | ---: |
| Copy one event | 25.29 → 25.22 | 51.94 → 52.27 | 84.25 → 82.83 | 1,008,780.5 → 1,011,885.5 |
| Process up to 128 in place | 29.69 → 30.11 | 39.52 → 38.73 | 62.90 → 61.40 | 1,425,519 → 1,341,111.5 |

## Checks and reproduction

Before timing, the [reference replay](../../bench/Replay.cpp) checks both dispatch APIs against a sorted-vector model, including acceptance and every trade. It compares FIFO snapshots every 4,096 events and at the end. Every 10M run produced 5,217,968 trades for 171,650,345 shares with combined digest `16858731512786516842`. The [field tests](../../tests/smoke.cpp) cover unknown tags, numeric CSV aliases, sequence advancement after rejection and a partial fill with large integer fields.

The [pilot files](pilots/) are excluded from the medians. An inlined validation experiment had no consistent throughput gain. The other pilots compared one-byte and two-byte tags. Each pilot used four alternating pairs per input, with 1M events for `quick` and 10M for `primary` at seed 42, depth 128 and 32 ticks per side. The initial per-operation profile uses the by-value API.

To verify the published data on any platform, run these commands from the repository root.

```sh
python3 bench/index_study.py --report results/event-size/first results/event-size/repeat
python3 -B results/event-size/queue.py --report results/event-size/first/queue results/event-size/repeat/queue
python3 -B results/event-size/queue.py --events 10000000 --report results/event-size/first/long results/event-size/repeat/long
```

To repeat the comparison, check out the revision that introduced this study. Use macOS for `--rss`. Omit that flag to collect timings alone on other systems. The layout probe uses the same C++ compiler as CMake.

```sh
set -eu
work=$(mktemp -d)
mkdir "$work/base"
git archive 25ccc2a99bdcfc550aaec66f9ff9c569e60c8c62 | tar -xf - -C "$work/base"
for source in "$work/base" .; do
    c++ -std=c++20 -O3 -DNDEBUG -I"$source/include" results/event-size/layout.cpp -o "$work/layout"
    "$work/layout"
done
for batch in first repeat; do
    control="$work/control-$batch"
    candidate="$work/candidate-$batch"
    cmake -S "$work/base" -B "$control" -DCMAKE_BUILD_TYPE=Release
    cmake -S . -B "$candidate" -DCMAKE_BUILD_TYPE=Release
    for build in "$control" "$candidate"; do
        cmake --build "$build" --parallel
        ctest --test-dir "$build" --output-on-failure
    done
    python3 bench/index_study.py "$control" "$candidate" --wide --rss --out "$work/$batch"
done
for batch in first repeat; do
    python3 -B results/event-size/queue.py --run "$work/$batch/queue" "$work/control-$batch" "$work/candidate-$batch"
done
for batch in first repeat; do
    python3 -B results/event-size/queue.py --events 10000000 --run "$work/$batch/long" "$work/control-$batch" "$work/candidate-$batch"
done
python3 bench/index_study.py --report "$work/first" "$work/repeat"
python3 -B results/event-size/queue.py --report "$work/first/queue" "$work/repeat/queue"
python3 -B results/event-size/queue.py --events 10000000 --report "$work/first/long" "$work/repeat/long"
```
