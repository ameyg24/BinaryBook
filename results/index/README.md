# Direct matching with a flat order-ID index

The matching engine checks every incoming ID for duplicates. When a sweep fills several resting orders, it also locates and removes each of their IDs. The [previous implementation](https://github.com/ameyg24/BinaryBook/tree/46cc028) recycled hash nodes but still linked them individually. The [new index](../../include/OrderIndex.hpp) stores IDs and stable FIFO iterators together in a contiguous table. It probes successive slots on collision. Erase moves an entry into the gap only if a lookup for that entry would pass through the gap. This keeps lookups correct across wraparound without accumulating deletion markers.

## Paired measurements

Apple M4, macOS 27.0 arm64, Apple Clang 17, C++20, Release with `-O3 -DNDEBUG`. One writer, no CPU pinning. Both builds ran on the same machine. Each pair ran the two binaries sequentially, reversing order on alternate pairs. Medians use six fresh processes per variant for each workload. The speed change compares the two median event rates.

| Synthetic workload | Control → flat (M events/s) | Change | p50 (ns) | p99 (ns) | p99.9 (ns) |
| --- | ---: | ---: | ---: | ---: | ---: |
| [10M, seed 42, target 128, reused output](primary.csv) | 21.18 → **24.74** | +16.8% | 42 → 42 | 125 → 125 | 208 → 167 |
| [1M, seed 917, target 1024, reused output](deep.csv) | 21.50 → **24.49** | +13.9% | 42 → 42 | 125 → 125 | 167 → 167 |
| [1M, seed 42, target 128, by value](value.csv) | 17.89 → **20.72** | +15.8% | 42 → 42 | 208 → 167 | 250 → 250 |

The flat index was faster in all six primary pairs. Primary rates ranged from 20.15 to 21.58M events/s for the control and 22.64 to 25.51M for the new build. The previous [published median](../dispatch/README.md) was 20.93M events/s. This study uses a freshly built control for the percentage. Clock steps are about 42 ns, so the one-step p99.9 difference on the primary tape is weak evidence, especially since it did not carry over to the deeper workload.

The [unchanged benchmark](../../bench/benchmark.cpp) pre-generates inputs, checks both result interfaces against the [sorted-vector model](../../bench/Replay.cpp), then warms a separate engine with up to 100,000 events. Each measured pass starts empty. Throughput includes dispatch and digest updates. A second pass times individual dispatches. Generation, verification, parsing, thread handoff, network I/O and final snapshot hashing are outside the timers.

All primary trials accepted 10M inputs, executed 5,217,968 trades for 171,650,345 shares and returned digest `16858731512786516842`. The digest covers ordered results and final FIFO state. Both builds also checked individual trades and live counts on every event and compared full snapshots every 4,096 events and at the end. [Index tests](../../tests/order_index.cpp) exercise 576 combinations of insertion and removal order around a wraparound collision, signed ID extremes, reuse and two remapped tapes with full state checks after every update.

## Trade-offs and exploratory runs

- [Four allocation pairs](allocations.csv) used reusable output from empty, 1M events, seed 42, target 128. Ordinary scalar C++ `operator new` calls fell from 350 to 214 (−38.9%). Cumulative requested bytes **rose from 21,872 to 28,816 (+31.7%)**. These counters exclude direct C and aligned allocations. They do not measure peak resident memory.
- At most one quarter of the slots are live. The table doubles when growing and retains its peak capacity. Growth briefly holds both arrays and costs O(N) under well-distributed hashing. Long collision clusters can make an individual lookup or deletion linear. This deterministic hash is intended for local simulations.
- The initial 1M-event pilots used three repetitions each. The [half-full prototype](pilot-candidate.csv) was slower than the [control](pilot-base.csv). The [quarter-full prototype](pilot-quarter.csv) also cached the shift used to select high hash bits. Both changes were retained together. The pilots are excluded from the paired results.
- The separate by-value profiler groups requests by operation and number of trades. Its [initial control](control_profile.csv) and [candidate](candidate_profile.csv) runs showed median p99.9 for adds with four or more fills increasing from 417 to 875 ns. In [four alternating follow-up pairs](profiles_repeat.csv), each with five passes per build, the corresponding medians were 375 and 333 ns. The initial slowdown did not reproduce consistently. No multi-fill tail improvement is claimed.

## Reproduce

From the project root, verify the published raw trial rows and print medians with `python3 bench/index_study.py --report results/index`. For fresh measurements, use a clean candidate checkout and the following commands. The output directory must be new.

```sh
work=$(mktemp -d)
mkdir "$work/control"
git archive 46cc028 | tar -xf - -C "$work/control"
cmake -S "$work/control" -B "$work/before" -DCMAKE_BUILD_TYPE=Release
cmake -S . -B "$work/after" -DCMAKE_BUILD_TYPE=Release
for build in "$work/before" "$work/after"; do
    cmake --build "$build" --parallel
    ctest --test-dir "$build" --output-on-failure
done
python3 bench/index_study.py "$work/before" "$work/after" --out "$work/results"
python3 bench/index_study.py --report "$work/results"
```
