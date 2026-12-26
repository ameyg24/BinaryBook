# Matching and event handoff

## Direct dispatch

One Apple M4 core at a time, macOS 27.0 arm64, Apple Clang 17, C++20, Release with -O3 -DNDEBUG. No pinning. Each number is the median of five trials. The control was a fresh build of [d826a9c](https://github.com/ameyg24/BinaryBook/commit/d826a9c). The new engine inlines order queries and reuses extracted ID and price nodes alongside the existing list cache. The third variant also reuses the caller's trade vector.

| Workload | Variant | M events/s | p50 | p99 | p99.9 |
| --- | --- | ---: | ---: | ---: | ---: |
| 10M, seed 42, target 128 | [Control](baseline.csv) | 13.74 | 42 ns | 291 ns | 375 ns |
| Same | [New engine, by value](optimized.csv) | 18.02 | 42 ns | 208 ns | 250 ns |
| Same | [New engine, reused output](reuse.csv) | **20.93** | 42 ns | 125 ns | 208 ns |
| 1M, seed 917, target 1024 | [Control](deep_baseline.csv) | 13.33 | 42 ns | 291 ns | 375 ns |
| Same | [New engine, by value](deep_optimized.csv) | 18.45 | 42 ns | 208 ns | 250 ns |
| Same | [New engine, reused output](deep_reuse.csv) | **21.63** | 42 ns | 125 ns | 208 ns |

The primary run exercised 5,126,116 limit adds, 1,502,477 market adds, 1,372,097 cancellations and 1,999,310 modifications. Both new interfaces and the baseline produced 5,217,968 executions for 171,650,345 shares with the same ordered result and final book digest. The new build compares both paths against an independent sorted-vector model outside timing. It checks all trade fields per event and full queue snapshots every 4,096 events and at the end.

The [benchmark](../../bench/benchmark.cpp) uses the [existing timing protocol](../README.md#protocol). Inputs are synthetic and pre-generated. Each throughput trial starts with an empty engine and includes dispatch, result consumption and digest updates. The reusable path retains the vector capacity until the pass ends. For latency, a separate pass times each dispatch including result creation or reset. The clock advances in roughly 42 ns steps. Parsing, network transit, queuing and verification are excluded. The original return-by-value interface gained 31.2% in the primary test. Opting into result reuse brought the combined gain to 52.3%.

## Allocation counts

The [allocation probe](../../bench/allocations.cpp) counts ordinary scalar C++ operator new calls during dispatch of one million events, seed 42 and target 128. No aligned or direct C allocations are counted. Requested bytes are cumulative. The caches retain storage and can increase resident memory.

| Mode | Calls | Requested bytes |
| --- | ---: | ---: |
| [Control](baseline_alloc.csv) | 1,278,742 | 51,690,224 |
| [By value](optimized_alloc.csv) | 451,128 | 16,953,504 |
| [Reusable, empty start](reuse_alloc.csv) | 350 | 21,872 |
| [Reusable, primed](primed_alloc.csv) | 0 | 0 |

Only the last row uses [258 setup events](priming.txt) outside the measurement. For each side it posts 128 distinct prices and sweeps them all, leaving an empty book. The setup took 551 calls. The measured sequence numbers are offset by 258. An unprimed control checks the trades and final book outside the allocation counters. Larger books, more prices, bigger sweeps or different allocators can still cause allocations. The throughput results above use no such prefix.

## Two-thread replay

The [pipeline](../../bench/pipeline.cpp) transfers 1M pre-generated events from one producer to one matching thread. Both variants use 1,024 slots, copy the same Event type, retry with yield on full or empty and drain on shutdown. The [SPSC ring](../../include/EventRing.hpp) uses separate 128-byte-aligned cursors and acquire/release publication. Only one producer and one consumer are supported. Busy retries trade CPU time for responsiveness.

Across [five alternating pairs](pipeline.csv), the mutex queue measured 4.52M events/s and the SPSC ring measured 18.46M events/s. The **4.08×** ratio compares two complete replay pipelines, including thread launch, handoff, matching, result digest and join. Each trial checks against sequential results and the exact final resting orders. No sockets are involved. The direct engine remains the choice when the input already lives on the matching thread.

## Reproduce

From the repository root, use `python3 bench/report.py results/dispatch` for the by-value comparison and `python3 bench/report.py results/dispatch reuse` for the reusable one. Run `bash bench/compare.sh d826a9c HEAD` to build both revisions and save fresh CSVs in a temporary directory. Runs vary with scheduling and CPU frequency. The original trials ran control, by-value and reusable in that order for the 10M input and in reverse for the deeper book.
