# Benchmark notes

Single-threaded in-memory synthetic replay, Apple M4 MacBook Air (10 CPU cores, 24 GiB), macOS 27.0 arm64, Apple Clang 17.0.0, CMake 4.1 Release, C++20, -O3 -DNDEBUG. No core pinning or frequency control. A run starts with an empty book. Both versions include event validation and sequence enforcement.

| Workload | Revision | Median M events/s | p50 | p99 | p99.9 |
| --- | --- | ---: | ---: | ---: | ---: |
| 10M events, seed 42, depth 128 | [Baseline](baseline.csv) | 11.40 | 83 ns | 292 ns | 375 ns |
| Same | [Optimized](optimized.csv) | 14.03 | 42 ns | 291 ns | 375 ns |
| 1M events, seed 917, depth 1024 | [Baseline](deep_baseline.csv) | 10.26 | 83 ns | 333 ns | 417 ns |
| Same | [Optimized](deep_optimized.csv) | 13.17 | 42 ns | 292 ns | 375 ns |

Each cell is the median of five trials. The primary throughput change was **+23.0%** and the deeper workload measured **+28.3%**. [A second comparison from fresh builds](repeat/) measured +23.7% and +28.3%. No meaningful change in the primary run's p99. The timer readings are quantized in roughly 42 ns steps on this machine. Avoid interpreting small differences or individual sub-tick measurements as accurate.

## What changed

[4d032be](https://github.com/ameyg24/BinaryBook/commit/4d032be) uses per-order list allocation, repeated lookups during cancellation and full replacements on quantity increases. [c1ee4b6](https://github.com/ameyg24/BinaryBook/commit/c1ee4b6) reuses detached list nodes, removes redundant lookups and splices same-price increases to the queue tail. These changes were measured together.

A separate instrumented binary counted ordinary scalar C++ allocation calls during one million dispatches, seed 42, target 128. [Baseline](baseline_alloc.csv) recorded 1,955,245 calls and 83,401,168 requested bytes. [Optimized](optimized_alloc.csv) recorded 1,278,742 calls and 51,690,224 bytes. This is **34.6% fewer calls** and **38.0% fewer cumulative requested bytes**. The counter excludes aligned allocations, allocator overhead and non-C++ allocations. It does not measure peak resident memory. Caching trades some retained space for fewer allocations.

## Protocol

1. Generate the input in memory using mt19937 and a separate sorted-vector model. The generator targets an active order count, chooses modifications and cancellations from live IDs and mixes market, passive and aggressive limit orders. Prices span 32 ticks on each side of 15000 cents. The depth parameter is an order count target across both sides, not a number of price levels.
2. Run an untimed comparison against the reference on every command. Check exact trade order and fields, accepted status, sequence, volume bounds, active count and absence of crossed quotes. Compare every resting ID, price, side and remaining quantity in queue order every 4096 events and at the end. For inputs up to 20,000 events compare that state after every command.
3. Warm up with up to 100,000 events. Each trial starts fresh. Time the full loop including dispatch, result consumption, digest updates and result destruction. Generation, verification, sorting, snapshot and file operations are excluded.
4. Measure latency in a separate pass around each processEvent call with steady_clock. Include result construction and timer overhead. Exclude result consumption and destruction. Sort all samples and use the nearest-rank percentile. This measures service time without network transit, concurrent clients or queueing.
5. Compare digests of ordered results and final book across all passes. The report checks matching workloads and totals across builds. Primary input had 5,126,116 limit adds, 1,502,477 market adds, 1,372,097 cancellations and 1,999,310 modifications. All were accepted. Each pass produced 5,217,968 trades for 171,650,345 shares. Rejections are covered separately in tests.

Run `python3 bench/report.py results/repeat` from the repo root to inspect the second set. Both sets were run sequentially on the same host, baseline first for depth 128 and optimized first for depth 1024. No claims are made about comparative performance on other machines or feeds.

## Recovery experiment

[Loopback output](loopback.txt) covers an initial aggregate price-level snapshot at sequence 128 and 10,000 increments. The publisher omits multiples of 100 and the final packet, duplicates delivered multiples of 37 and swaps adjacent packets at multiples of 53 within batches. The receiver verifies every reconstructed image. TCP recovery counts include early requests caused by reordering and timeouts. Counts can vary with scheduling. These are correctness observations, separate from the matching benchmark.
