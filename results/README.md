# Benchmark notes

The [SPSC backpressure study](pending/) compares producer limits in a 1,024-slot queue. It reports first-attempt-to-result latency, throughput, retries and the worst delays on identical synthetic inputs.

See the [event size study](event-size/) for peak replay memory, [repricing](reprice/) and [price-level caching](levels/) for direct matching, [compact FIFOs](compact/) for allocation sizes and [in-place SPSC consumption](drain/) for two-thread throughput and latency. The earlier comparisons below retain their original inputs and revisions.

Single-threaded in-memory synthetic replay, Apple M4 MacBook Air (10 CPU cores, 24 GiB), macOS 27.0 arm64, Apple Clang 17.0.0, CMake 4.1 Release, C++20, -O3 -DNDEBUG. No core pinning or frequency control. A run starts with an empty book. Both versions include event validation and sequence enforcement.

| Workload | Revision | Median M events/s | p50 | p99 | p99.9 |
| --- | --- | ---: | ---: | ---: | ---: |
| 10M events, seed 42, depth 128 | [Baseline](baseline.csv) | 11.40 | 83 ns | 292 ns | 375 ns |
| Same | [Optimized](optimized.csv) | 14.03 | 42 ns | 291 ns | 375 ns |
| 1M events, seed 917, depth 1024 | [Baseline](deep_baseline.csv) | 10.26 | 83 ns | 333 ns | 417 ns |
| Same | [Optimized](deep_optimized.csv) | 13.17 | 42 ns | 292 ns | 375 ns |

Each cell is the median of five trials. The primary throughput change was **+23.0%** and the deeper workload measured **+28.3%**. [A second comparison from fresh builds](repeat/) measured +23.7% and +28.3%. A [follow-up run](engine-check.csv) measured 13.99M events/s with the same digest and 5,217,968 trades. No meaningful change in the primary run's p99. The timer readings are quantized in roughly 42 ns steps on this machine. Avoid interpreting small differences or individual sub-tick measurements as accurate.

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

## Latency by event and trade count

Does a higher overall event rate also help orders that match several resting orders? On this input, the slowest group by p99 was new orders that produced at least four trades. Its p99 stayed at 417 ns across revisions.

| Event | Events per trial | Baseline p99 | Optimized p99 |
| --- | ---: | ---: | ---: |
| Cancel | 138,715 | 125 ns | 84 ns |
| Modify | 199,688 | 208 ns | 167 ns |
| Add, no trades | 472,859 | 125 ns | 125 ns |
| Add, 1 trade | 46,844 | 84 ns | 84 ns |
| Add, 2 trades | 47,607 | 167 ns | 167 ns |
| Add, 3 trades | 40,218 | 209 ns | 250 ns |
| Add, 4+ trades | 54,069 | 417 ns | 417 ns |

The [profiling harness](../bench/profile.cpp) uses 1M events, seed 42, target depth 128 and the same machine and Release settings as above. It runs reference verification and one full warm-up before five fresh trials. Each sample times only processEvent. Classification and sorting happen after timing. The table shows median trial p99. Add groups combine limit and market orders. No modifications crossed on this input. Differences of about 42 ns are one timer tick, including the apparent increase for three trades.

Compare the [baseline](profile_baseline.csv) and [optimized](profile_optimized.csv) with `python3 bench/profile_report.py`. Run `bash bench/profile.sh` to build the same harness against both revisions. The breakdown by trade count follows the analysis in [brprojects' C++ limit order book](https://github.com/brprojects/Limit-Order-Book). The two engines support different order types and use different benchmarks.

## Recovery experiment

The [original subscriber](loopback.txt) requested one TCP replay per missing sequence as soon as it observed a gap. With a sequence of 1, 3, 2, that policy retrieves 2 over TCP and then discards the late UDP copy. The new subscriber holds 3, processes 2 when it arrives and releases 3. If a range is still missing at the batch boundary, one TCP request specifies its first sequence and count.

| Fault schedule | Updates omitted | Eager requests | Buffered requests | Buffered + ranges | Change vs eager | Peak updates held with ranges |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Clean | 0 | 0 | 0 | 0 | — | 0 |
| Adjacent reordering | 0 | 178 | 12 | 12 | −93.3% | 1 |
| Loss, duplicates and reordering | 101 | 276 | 112 | 112 | −59.4% | 11 |
| Eight-update bursts | 504 | 504 | 504 | 63 | −87.5% | 7 |

**What the experiment isolates.** Buffering accounts for the mixed-case reduction. With burst loss the subscriber still retrieves all 504 missing updates. Grouping eight consecutive updates into one request cuts the number of application-level replay requests to 63. Counts exclude the initial snapshot, UDP batch triggers and stop command. They do not measure latency, bandwidth or TCP packet counts.

**Trade-off.** A real gap can hold later updates until the final sequence arrives or a 10 ms socket idle timeout fires. Peak held counts valid datagrams awaiting application after a receive step. A swap involving the final sequence triggers early recovery, explaining the 12 requests even with no scheduled loss in the reorder test. The [policy tests](../tests/recovery.cpp) check all 65,536 loss masks for a 16-update batch delivered in order and verify one request per contiguous gap. Separate tests exercise late packets and duplicates.

**Protocol.** Each trial builds a journal with seed 42 and target depth 128. Every policy starts from a TCP snapshot at sequence 128 and consumes sequences 129 through 10,128 over local sockets. One batch of 16 is in flight. Reordering swaps adjacent updates at multiples of 53 within the same batch. Mixed also omits multiples of 100 and the final update and duplicates remaining multiples of 37. Burst omits the first eight of every 160 updates. The three policies run in the same executable against the same journal. Buffered alone requests each missing update individually.

Across [five trials](recovery.csv), all 60 runs matched the engine's aggregate bid and ask quantities at the snapshot and every subsequent sequence. Each run checks 10,001 images and stops at the first difference. The table shows median requests and maximum queued updates. Local scheduling can affect timeout counts. Run `python3 bench/recovery.py > build-release/recovery.csv` from the repository root after a Release build.

**Design references.** [Owen Strength's description of his CTC internship](https://www.ow3n.dev/) motivated testing packet faults alongside book comparisons. [Victoria Ma's HRT internship write-up](https://www.hudsonrivertrading.com/hrtbeat/intern-spotlight-2025-software-engineering-summer-projects/) illustrates measuring the effect of grouping updates. The range request borrows the first-sequence and message-count concept from [Nasdaq MoldUDP64, page 5](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf). BinaryBook uses its own TCP replay format and has no exchange compatibility requirement.
