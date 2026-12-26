"""Run five loopback comparisons, retaining all trials as CSV on stdout."""
import csv
import statistics
import subprocess
import sys

scenarios = {"clean": 0, "reorder": 0, "mixed": 101, "burst": 504}
policies = ("eager", "buffered", "ranges")
requests = {(s, p): [] for s in scenarios for p in policies}
binary = sys.argv[1] if len(sys.argv) > 1 else "./build-release/feed_demo"
for trial in range(1, 6):
    output = subprocess.check_output([binary, "--compare"], text=True)
    data = csv.DictReader(output.splitlines())
    if trial == 1:
        writer = csv.DictWriter(sys.stdout, ["trial"] + data.fieldnames, lineterminator="\n")
        writer.writeheader()
    seen = set()
    for row in data:
        key = row["scenario"], row["policy"]
        if key in seen or key not in requests:
            raise ValueError(f"Unexpected observation {key}")
        seen.add(key)
        dropped = int(row["dropped"])
        recovered = int(row["tcp_recovered"])
        count = int(row["tcp_requests"])
        if (dropped != scenarios[key[0]] or recovered + int(row["udp_applied"]) != 10000
                or recovered < dropped or not count <= recovered <= 16 * count
                or (key[1] != "ranges" and count != recovered)
                or int(row["mismatches"]) or int(row["verified_images"]) != 10001):
            raise ValueError(f"Inconsistent observation {row}")
        requests[key].append(count)
        writer.writerow(dict(trial=trial, **row))
    if seen != set(requests):
        raise ValueError("Missing comparison")

for scenario in scenarios:
    medians = [statistics.median(requests[scenario, p]) for p in policies]
    change = f"{100*(medians[2]/medians[0]-1):+.1f}%" if medians[0] else "n/a"
    print(scenario, dict(zip(policies, medians)), change, file=sys.stderr)
