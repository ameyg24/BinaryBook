"""Validate paired SPSC consumer measurements, including both legacy controls."""
import argparse
import csv
from pathlib import Path
from statistics import median


# Seed 42, depth 128, 32 ticks per side. The combined digests include every
# resting order in FIFO order and match the independent direct replay study.
TAPES = {
    1_000_000: (518926, 17088029, 18339942726837507094, 18075207143008045452),
    10_000_000: (5217968, 171650345, 14722456856036352107, 16858731512786516842),
}


def load(path, events, paired):
    with path.open() as stream:
        rows = [{k: v if k == "queue" else int(v) for k, v in r.items()}
                for r in csv.DictReader(stream)]
    if len(rows) != (12 if paired else 10):
        raise ValueError(f"{path}: missing or extra trial")
    trades, shares, digest, combined = TAPES[events]
    for i, row in enumerate(rows):
        run = i // 2 + 1
        single = (run + i % 2) % 2 == 0
        queue = "spsc" if single else ("drain" if paired else "mutex")
        expected = dict(run=run, queue=queue, events=events, capacity=1024, accepted=events,
                        trades=trades, shares=shares, result_digest=digest)
        if paired:
            limit = 1 if single else 128
            expected.update(limit=limit, combined_digest=combined)
            if not (0 < row["releases"] <= events <= limit * row["releases"]
                    and row["full_retries"] >= 0
                    and 0 <= row["p50_ns"] <= row["p99_ns"] <= row["p999_ns"]):
                raise ValueError(f"{path}: invalid profile for {queue} run {run}")
        if row["elapsed_ns"] <= 0 or any(row[k] != v for k, v in expected.items()):
            raise ValueError(f"{path}: workload, order or replay mismatch at row {i + 1}")
    return rows


def rates(rows, queue):
    return [r["events"] * 1000 / r["elapsed_ns"] for r in rows if r["queue"] == queue]


def report(directories):
    if not directories or len(set(d.resolve() for d in directories)) != len(directories):
        raise ValueError("supply distinct batch directories")
    for name in ("control", "legacy"):
        rows = [r for d in directories for r in load(d / (name + ".csv"), 1_000_000, False)]
        for queue in ("mutex", "spsc"):
            print(f"{name} {queue} median {median(rates(rows, queue)):.4f} M/s")

    for name, events in (("primary", 1_000_000), ("long", 10_000_000)):
        rows = [r for d in directories for r in load(d / (name + ".csv"), events, True)]
        print(f"{events} events")
        base, drain = (rates(rows, q) for q in ("spsc", "drain"))
        wins = sum(y > x for x, y in zip(base, drain))
        for queue, speeds in (("spsc", base), ("drain", drain)):
            print(f"{queue} {median(speeds):.4f} M/s [{min(speeds):.4f}, {max(speeds):.4f}]")
        print(f"change {(median(drain)/median(base) - 1) * 100:+.2f}% faster in {wins}/{len(base)}")
        for key in ("p50_ns", "p99_ns", "p999_ns", "releases", "full_retries"):
            a, b = ([r[key] for r in rows if r["queue"] == q] for q in ("spsc", "drain"))
            print(f"{key} {median(a)} -> {median(b)}, "
                  f"lower in {sum(y < x for x, y in zip(a, b))}/{len(a)} pairs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directories", type=Path, nargs="+")
    report(parser.parse_args().directories)
