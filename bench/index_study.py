"""Run alternating pairs of two Release builds and check their replay digests."""
import argparse
import csv
import io
from pathlib import Path
from statistics import median
import subprocess


def run(build, program, *args):
    result = subprocess.run([str(build.resolve() / program), *map(str, args)],
                            stdout=subprocess.PIPE, text=True, check=True)
    return list(csv.DictReader(io.StringIO(result.stdout)))


def save(path, rows):
    with path.open("x", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def pairs(builds, count):
    for pair in range(count):
        for slot, (label, build) in enumerate(builds if pair % 2 == 0 else reversed(builds)):
            yield dict(pair=pair + 1, slot=slot + 1, variant=label), build


def check(*batches, workload=None):
    if not batches or any(len(batch) != 12 for batch in batches):
        raise ValueError("expected six pairs per batch")
    rows = [row for batch in batches for row in batch]
    reference = None
    speeds = {"control": [], "candidate": []}
    order = list(pairs([("control", None), ("candidate", None)], 6))
    for row, (position, _) in zip(rows, order * len(batches)):
        if any(str(row[k]) != str(v) for k, v in position.items()):
            raise ValueError("wrong trial order")
        # Older binaries used a fixed 32 ticks per side and omitted this column.
        inputs = tuple(int(row[k]) for k in ("events", "seed", "depth")) + (int(row.get("ticks", 32)),)
        if workload is not None and inputs != workload:
            raise ValueError("workload mismatch")
        signature = inputs + tuple(row[k] for k in ("limit", "market", "cancel", "modify",
                                                    "accepted", "trades", "shares", "digest"))
        if reference is None:
            reference = signature
        if signature != reference or row["accepted"] != row["events"]:
            raise ValueError("input, acceptance, trades or final book diverged")
        speeds[row["variant"]].append(int(row["events"]) * 1000 / int(row["elapsed_ns"]))
    for variant, rates in speeds.items():
        group = [r for r in rows if r["variant"] == variant]
        tails = [median(int(r[key]) for r in group) for key in ("p50_ns", "p99_ns", "p999_ns")]
        print(f"{variant} {median(rates):.4f} M/s [{min(rates):.4f}, {max(rates):.4f}] "
              f"p50/p99/p99.9 {tails} ns")
    a, b = speeds["control"], speeds["candidate"]
    print(f"median throughput change {(median(b)/median(a)-1)*100:.2f}%, "
          f"faster in {sum(y > x for x, y in zip(a, b))} of {len(a)} pairs")


def check_allocations(counts):
    totals = {}
    if len(counts) != 24:
        raise ValueError("expected three operations per build in four pairs")
    for tag, _ in pairs([("control", None), ("candidate", None)], 4):
        group = [r for r in counts if all(r[k] == str(v) for k, v in tag.items())]
        if {r["type"] for r in group} != {"add", "modify", "cancel"}:
            raise ValueError("missing allocation bucket")
        total = tuple(sum(int(r[k]) for r in group) for k in ("events", "new_calls", "requested_bytes"))
        if total[0] != 1000000 or totals.setdefault(tag["variant"], total) != total:
            raise ValueError("allocation trials disagree")
    return totals


STANDARD = {"primary": (10000000, 42, 128, 32), "deep": (1000000, 917, 1024, 32)}
WIDE = {"wide": (1000000, 1287, 128, 512), "sparse": (1000000, 917, 1024, 4096)}
VALUE = (1000000, 42, 128, 32)


def report(directories):
    if len({d.resolve() for d in directories}) != len(directories):
        raise ValueError("duplicate measurement directory")

    def read(directory, name):
        with (directory / (name + ".csv")).open() as stream:
            return list(csv.DictReader(stream))

    workloads = dict(STANDARD, value=VALUE)
    if any((d / (name + ".csv")).exists() for d in directories for name in WIDE):
        workloads.update(WIDE)
    for name, workload in workloads.items():
        print(name)
        check(*(read(d, name) for d in directories), workload=workload)

    counts = [check_allocations(read(d, "allocations")) for d in directories]
    if any(totals != counts[0] for totals in counts):
        raise ValueError("allocation batches disagree")
    for variant, (events, calls, size) in counts[0].items():
        print(f"{variant} {calls} scalar new calls, {size} requested bytes in {events} events")


def study(builds, out, wide=False):
    out.mkdir(parents=True, exist_ok=False)
    workloads = dict(STANDARD)
    if wide:
        workloads.update(WIDE)
    for name, workload in workloads.items():
        events, seed, depth, ticks = workload
        rows = []
        for tag, build in pairs(builds, 6):
            extra = [] if ticks == 32 else [ticks]
            sample, = run(build, "book_reuse", events, 1, seed, depth, *extra)
            rows.append(dict(**tag, **sample))
        save(out / (name + ".csv"), rows)
        print(name, flush=True)
        check(rows, workload=workload)

    allocations = []
    for tag, build in pairs(builds, 4):
        counts = run(build, "book_allocations", "--reuse")
        if sum(int(r["events"]) for r in counts) != 1000000:
            raise ValueError("allocation probe workload mismatch")
        allocations.extend(dict(**tag, **r) for r in counts)
    save(out / "allocations.csv", allocations)
    # The existing per-operation profiler uses the by-value API.
    for variant, build in builds:
        save(out / (variant + "_profile.csv"), run(build, "book_profile", 1000000))

    # Follow-up after observing variable multi-fill tails in the initial profile.
    profiles, value = [], []
    for tag, build in pairs(builds, 6):
        trial, = run(build, "book_bench", 1000000, 1, 42, 128)
        value.append(dict(**tag, **trial))
        if tag["pair"] <= 4:
            trials = run(build, "book_profile", 1000000)
            profiles.extend(dict(**tag, **r) for r in trials)
    save(out / "value.csv", value)
    save(out / "profiles_repeat.csv", profiles)
    check(value, workload=VALUE)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("control", type=Path, nargs="?")
    parser.add_argument("candidate", type=Path, nargs="?")
    parser.add_argument("--wide", action="store_true", help="also measure 512 and 4096 ticks per side")
    modes = parser.add_mutually_exclusive_group(required=True)
    modes.add_argument("--out", type=Path, help="new measurements directory")
    modes.add_argument("--report", type=Path, nargs="+", help="validate and pool matching runs")
    opts = parser.parse_args()
    if opts.report:
        if opts.control or opts.candidate or opts.wide:
            parser.error("--report only takes results directories")
        report(opts.report)
    else:
        if not opts.control or not opts.candidate:
            parser.error("--out requires control and candidate build directories")
        study([("control", opts.control), ("candidate", opts.candidate)], opts.out, opts.wide)
