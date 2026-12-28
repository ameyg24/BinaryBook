"""Compare raw runs from book_bench without choosing a fastest trial."""
import csv
import statistics
import sys
from pathlib import Path


def rows(path):
    with path.open() as stream:
        return [{k: int(v) for k, v in row.items()} for row in csv.DictReader(stream)]


def compare(folder, prefix, variant="optimized"):
    base, opt = (rows(folder / f"{prefix}{name}.csv") for name in ["baseline", variant])
    if len(base) != len(opt) or not base:
        raise ValueError("Missing or unmatched trials")
    keys = ["events", "seed", "depth", "limit", "market", "cancel", "modify",
            "accepted", "trades", "shares", "digest"]
    for row in base + opt:
        if row.get("ticks", 32) != base[0].get("ticks", 32) or any(row[k] != base[0][k] for k in keys):
            raise ValueError("Different workload or results")
        if sum(row[k] for k in ["limit", "market", "cancel", "modify"]) != row["events"]:
            raise ValueError("Inconsistent event counts")
    rates = []
    for name, runs in [("baseline", base), (variant, opt)]:
        speed = [r["events"] * 1000 / r["elapsed_ns"] for r in runs]
        rates.append(statistics.median(speed))
        latency = [statistics.median(r[k] for r in runs) for k in ["p50_ns", "p99_ns", "p999_ns"]]
        print(f'{runs[0]["depth"]} {name} {rates[-1]:.3f} M/s '
              f'[{min(speed):.3f}, {max(speed):.3f}] p50/p99/p99.9 {latency} ns')
    print(f"Throughput change {100*(rates[1]/rates[0]-1):+.2f}%")


if __name__ == "__main__":
    folder = Path(sys.argv[1] if len(sys.argv) > 1 else "results")
    variant = sys.argv[2] if len(sys.argv) > 2 else "optimized"
    for prefix in ["", "deep_"]:
        compare(folder, prefix, variant)
    for key in ["new_calls", "requested_bytes"]:
        before, after = (sum(int(row[key]) for row in csv.DictReader((folder / f"{name}_alloc.csv")
                         .read_text().splitlines())) for name in ["baseline", variant])
        print(f"{key} {before} -> {after} ({100*(after/before-1):+.2f}%)")

    if (folder / "pipeline.csv").exists():
        with (folder / "pipeline.csv").open() as stream:
            trials = list(csv.DictReader(stream))
        keys = ["capacity", "events", "accepted", "trades", "shares", "result_digest"]
        if len({tuple(r[k] for k in keys) for r in trials}) != 1 or len(trials) != 10:
            raise ValueError("Mismatched pipeline runs")
        rates = []
        for queue in ["mutex", "spsc"]:
            runs = [r for r in trials if r["queue"] == queue]
            if sorted(int(r["run"]) for r in runs) != [1, 2, 3, 4, 5]:
                raise ValueError("Missing trial")
            rates.append(statistics.median(int(r["events"])*1000/int(r["elapsed_ns"]) for r in runs))
            print(f"{queue} {rates[-1]:.3f} M/s")
        print(f"Pipeline speedup {rates[1]/rates[0]:.2f}x")
