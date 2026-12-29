# Processing available events in place

A producer writes individual events into a 1,024-slot single-producer, single-consumer (SPSC) ring. The matching thread can now process up to 128 published events directly in the ring and release their slots together. The 128-event limit is a ceiling. A single available event can be processed immediately.

## Two-thread throughput

With 1M synthetic events, the in-place consumer improved median throughput by **17.7%** against the same build's single-event SPSC consumer. It won 23 of 24 pairs. The 10M replay improved in all 24 pairs. Both paths still publish individual events and use the same matching code, result buffer and retry policy.

| Replay | Single pop | In place | Change | Faster pairs |
| --- | ---: | ---: | ---: | ---: |
| 1M events | 22.66M/s | **26.68M/s** | +17.71% | 23/24 |
| 10M events | 22.48M/s | **25.84M/s** | +14.94% | 24/24 |

| Release builds | First | Second | Third | Fourth |
| --- | ---: | ---: | ---: | ---: |
| 1M change | [+18.35%](first/primary.csv) | [+16.21%](repeat/primary.csv) | [+18.23%](third/primary.csv) | [+16.96%](fourth/primary.csv) |
| 10M change | [+16.43%](first/long.csv) | [+14.63%](repeat/long.csv) | [+12.30%](third/long.csv) | [+17.55%](fourth/long.csv) |

All trials count, including the 1M pair in which the in-place consumer slowed. The 1M rates ranged from 18.39–24.30M/s for single pop and 17.16–28.75M/s in place. The longer replay ranged from 21.08–23.91M/s and 24.23–27.48M/s respectively.

## Backpressure and latency

The profile starts at the first enqueue attempt and ends after the matching thread consumes the result. These **microseconds** include queueing and backpressure. The [direct engine measurements](../levels/) time dispatch alone in nanoseconds.

| Median per-trial measurement | 1M single → in place | 10M single → in place |
| --- | ---: | ---: |
| p50 | 52.92 → 40.58 µs | 54.63 → 41.04 µs |
| p99 | 60.77 → 46.08 µs | 62.27 → 47.31 µs |
| p99.9 | 65.79 → 50.33 µs | 76.81 → 53.83 µs |
| Consumer slot releases | 1,000,000 → 7,871 | 10,000,000 → 78,440 |
| Full-queue retries | 99,834.5 → 152,119.5 | 1,085,060 → 1,549,032.5 |

Fewer release stores helped the consumer. Holding slots until the end of each prefix increased producer retries in **every** profile pair, by 52.4% and 42.8% on the respective medians. This experiment measures a saturated queue with yielding retries. It cannot establish CPU savings or latency for a paced live feed.

The 1M p99 improved in 24/24 pairs and p99.9 in 22/24. Scheduling outliers remain material. The worst observed 1M trial p99.9 was **682.04 µs** in place versus **498.13 µs** for single pop. On 10M events both tail percentiles improved in 23/24 pairs.

## How the ring works

The producer still publishes each slot with a release store. The consumer uses an acquire load to observe a published prefix. It can reuse that observation until it reaches the end of the prefix, even if the producer has published more in the meantime. The consumer performs a single release store after the visits. The producer must observe that progress before reusing the slots. See [EventRing](../../include/EventRing.hpp) and the [wraparound and interruption tests](../../tests/ring.cpp).

- The original `tryPop` copies one event and immediately returns its slot to the producer. The new `consumeUpTo` passes a borrowed `const Event&` to a callback. The callback must finish using that reference before it returns and must never recursively consume from the same ring.
- A slow callback holds the whole prefix. If a callback throws, the ring removes only successfully visited events. The throwing event stays queued. A callback may already have changed external state, so automatic retry would be unsafe. The benchmark aborts and joins the producer on failure.
- Only the consumer mutates the book. The producer yields and retries on full. On empty, the consumer checks the producer's completion flag and tries once more after observing completion to cover a racing final publication.

## Measurement protocol

Apple M4, macOS 27.0 arm64, Apple Clang 17, C++20, CMake Release with `-O3 -DNDEBUG`, no core pinning. Both workloads use [generated commands](../../bench/Replay.cpp), seed 42, target 128 active orders and 32 price ticks per side. Each build runs six alternating pairs per tape. Each trial starts with a fresh queue and engine. Rates use the median of per-trial rates and percentages use unrounded medians.

The [pipeline driver](../../bench/pipeline.cpp) runs two passes for each consumer. The throughput pass includes thread launch, all pushes, retries, handoff, validation, matching, ordered result digest and join. Generation, verification, the final book snapshot and CSV output are outside timing. The profile pass records each event from immediately before its first push attempt through matching and result consumption. This includes time waiting for free slots. Per-event timestamps and counters add overhead, so the profile is separate. Percentiles are computed per trial, then summarized by the median across trials. Neither pass uses a socket.

Before timing, an independent vector model checks the generated tape. Every measured and profiled run must match the sequential engine's acceptance count, ordered result digest and exact final FIFO snapshot. The combined result and state digests match the corresponding [1M](../levels/first/value.csv) and [10M](../levels/first/primary.csv) direct runs. The 1M tape executes 518,926 trades for 17,088,029 shares. The 10M tape executes 5,217,968 trades for 171,650,345 shares.

### Controls and pilot observations

The unmodified [014a7fc control](https://github.com/ameyg24/BinaryBook/commit/014a7fcad00dfbcabb80c302900c2782c1f3add4) and the new binary also ran the original 1M mutex and single-pop comparison. Across 20 runs per queue in each version, SPSC medians were 22.28M/s and 22.40M/s. Mutex medians were 5.04M/s and 5.67M/s. These separate checks use the default driver with no profile passes. The table above uses the paired single-pop control from the same executable. The [historical 18.46M/s and 4.08× ratio](../dispatch/#two-thread-replay) came from an earlier matching engine.

| Default driver | First | Second | Third | Fourth |
| --- | --- | --- | --- | --- |
| Original binary | [CSV](first/control.csv) | [CSV](repeat/control.csv) | [CSV](third/control.csv) | [CSV](fourth/control.csv) |
| New binary | [CSV](first/legacy.csv) | [CSV](repeat/legacy.csv) | [CSV](third/legacy.csv) | [CSV](fourth/legacy.csv) |

The [exploratory pressure probe](pilot/pressure.csv) counted a median of 181,229 full retries and nine empty waits per million events on the original SPSC path. These counters came from a separate instrumented build. [Pilot runs](pilot/) tested limits of 1, 8, 32 and 128. The 128-event limit had the highest pilot median of those four. It remains adjustable. The [initial trial series](pilot/initial/) exposed a benchmark flaw. A draft created a fresh output object on every single-event pop and Apple Clang emitted extra stores in the control loop. We restored the original scratch object reuse and reran every batch. Pilot and draft rows are excluded from all reported comparisons.

## Reproduction

Validate the published samples from the repository root with

```sh
python3 bench/drain_report.py results/drain/first results/drain/repeat results/drain/third results/drain/fourth
```

To measure fresh trials, use a clean checkout of this revision. The original control runs before the candidate in batches one and three, after it in two and four.

```sh
set -eu
work=$(mktemp -d)
mkdir "$work/base"
git archive 014a7fcad00dfbcabb80c302900c2782c1f3add4 | tar -xf - -C "$work/base"
for batch in first repeat third fourth; do
    out="$work/$batch"
    mkdir "$out"
    base="$work/control-$batch"
    build="$work/build-$batch"
    cmake -S "$work/base" -B "$base" -DCMAKE_BUILD_TYPE=Release
    cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release
    for dir in "$base" "$build"; do
        cmake --build "$dir" --parallel
        ctest --test-dir "$dir" --output-on-failure
    done
    case "$batch" in first|third) "$base/book_pipeline" 1000000 > "$out/control.csv" ;; esac
    "$build/book_pipeline" 1000000 > "$out/legacy.csv"
    "$build/book_pipeline" 1000000 --drain 128 > "$out/primary.csv"
    "$build/book_pipeline" 10000000 --drain 128 > "$out/long.csv"
    case "$batch" in repeat|fourth) "$base/book_pipeline" 1000000 > "$out/control.csv" ;; esac
done
python3 bench/drain_report.py "$work/first" "$work/repeat" "$work/third" "$work/fourth"
```
