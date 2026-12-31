"""Check both consumers with the same inputs and a fresh process per build."""
import argparse
from pathlib import Path
from statistics import median
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "bench"))
import drain_report
from index_study import pairs


def measure(out, control, candidate, *, events):
    out.mkdir(parents=True)
    for tag, build in pairs([("control", control), ("candidate", candidate)], 2):
        path = out / f"{tag['pair']}-{tag['slot']}-{tag['variant']}.csv"
        with path.open("x") as stream:
            subprocess.run([build / "book_pipeline", str(events), "--drain", "128"],
                           stdout=stream, check=True)


def report(directories, events):
    if len(set(d.resolve() for d in directories)) != len(directories):
        raise ValueError("duplicate measurement directory")
    results = {"control": [], "candidate": []}
    for directory in directories:
        for tag, _ in pairs(list(results.items()), 2):
            path = directory / f"{tag['pair']}-{tag['slot']}-{tag['variant']}.csv"
            results[tag["variant"]].extend(drain_report.load(path, events, True))
    for queue in ("spsc", "drain"):
        for variant, rows in results.items():
            rates = drain_report.rates(rows, queue)
            samples = [r for r in rows if r["queue"] == queue]
            print(queue, variant, f"{len(rates)} runs, {median(rates):.4f} M/s",
                  *(f"{k}={median(r[k] for r in samples)}"
                    for k in ("p50_ns", "p99_ns", "p999_ns", "full_retries")))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--events", type=int, choices=tuple(drain_report.TAPES), default=1_000_000)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--run", nargs=3, type=Path, metavar=("OUT", "CONTROL", "CANDIDATE"))
    mode.add_argument("--report", nargs="+", type=Path)
    args = parser.parse_args()
    if args.run:
        measure(*args.run, events=args.events)
    else:
        report(args.report, args.events)
