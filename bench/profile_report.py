"""Check paired runs on the same input and report per-bucket median p99."""
import csv
import statistics
import sys
from pathlib import Path

folder = Path(sys.argv[1] if len(sys.argv) > 1 else "results")
profiles = []
for version in ("baseline", "optimized"):
    with (folder / f"profile_{version}.csv").open() as stream:
        rows = list(csv.DictReader(stream))
    groups = {}
    for row in rows:
        groups.setdefault(row["bucket"], []).append(row)
    if set(groups) != {"cancel", "modify", "add_0", "add_1", "add_2", "add_3", "add_4plus"}:
        raise ValueError("Missing bucket")
    if sum(int(group[0]["events"]) for group in groups.values()) != 1000000:
        raise ValueError("Expected 1M events per trial")
    profiles.append(groups)

for key in profiles[0]:
    a, b = (profile[key] for profile in profiles)
    for group in (a, b):
        if sorted(int(row["trial"]) for row in group) != [1, 2, 3, 4, 5]:
            raise ValueError("Missing trial")
    if len({(r["events"], r["trades"]) for r in a+b}) != 1:
        raise ValueError(f"Mismatched workload for {key}")
    before, after = (statistics.median(int(r["p99_ns"]) for r in g) for g in (a, b))
    print(f'{key:10} {a[0]["events"]:>7} events {a[0]["trades"]:>7} trades  p99 {before} -> {after} ns')
