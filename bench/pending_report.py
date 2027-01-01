"""Validate the two-thread admission study and summarize alternating pairs."""
import argparse
import csv
from pathlib import Path
from statistics import median

import drain_report


def load(path, events, limit):
    trades, shares, digest, combined = drain_report.TAPES[events]
    with path.open() as stream:
        rows = [{k: v if k == "queue" else int(v) for k, v in r.items()}
                for r in csv.DictReader(stream)]
    if len(rows) != 12:
        raise ValueError(f"{path}: expected six pairs")
    for i, row in enumerate(rows):
        run = i // 2 + 1
        control = (run + i % 2) % 2 == 0
        pending = 1024 if control else 64
        expected = dict(run=run, queue="drain" if control else "bounded",
                        max_pending=pending, capacity=1024, limit=limit, events=events,
                        accepted=events, trades=trades, shares=shares,
                        result_digest=digest, combined_digest=combined)
        if any(row[k] != v for k, v in expected.items()):
            raise ValueError(f"{path}: workload, replay or ordering mismatch at row {i + 1}")
        if not (row["elapsed_ns"] > 0 and row["profile_elapsed_ns"] > 0
                and 0 < row["releases"] <= events <= min(limit, pending) * row["releases"]
                and row["push_retries"] >= 0
                and 0 <= row["p50_ns"] <= row["p99_ns"] <= row["p999_ns"]
                <= row["max_ns"] <= row["profile_elapsed_ns"]):
            raise ValueError(f"{path}: invalid measurement at row {i + 1}")
    return rows


def report(directories):
    if len(set(d.resolve() for d in directories)) != len(directories):
        raise ValueError("duplicate batch directory")
    for variant in ("parent", "legacy"):
        rows = [r for d in directories
                for r in drain_report.load(d / f"{variant}.csv", 1_000_000, True)]
        for queue in ("spsc", "drain"):
            print(variant, queue, f"{median(drain_report.rates(rows, queue)):.4f} M/s",
                  *(f"{key}={median(r[key] for r in rows if r['queue'] == queue)}"
                    for key in ("p50_ns", "p99_ns", "p999_ns", "full_retries")))
    for name, events, limit in (("primary", 1_000_000, 128), ("long", 10_000_000, 128),
                                ("short-drain", 1_000_000, 32)):
        rows = [r for d in directories for r in load(d / f"{name}.csv", events, limit)]
        print(f"{name} · {events} events · drain {limit} · 1024 to 64 pending")
        for key in ("M/s", "p50_ns", "p99_ns", "p999_ns", "max_ns", "push_retries",
                    "releases", "profile_elapsed_ns"):
            a, b = (drain_report.rates(rows, q) if key == "M/s" else
                    [r[key] for r in rows if r["queue"] == q] for q in ("drain", "bounded"))
            before, after = median(a), median(b)
            delta = f"{(after / before - 1) * 100:+.2f}%" if before else "n/a"
            lower = sum(y < x for x, y in zip(a, b))
            print(f"  {key} {before:.4f} -> {after:.4f} ({delta}), lower in {lower}/{len(a)}")
            if key in ("p999_ns", "max_ns"):
                print(f"    highest trial {max(a)} -> {max(b)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directories", nargs="+", type=Path)
    report(parser.parse_args().directories)
