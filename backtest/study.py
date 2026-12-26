"""Run paired simulations and audit detailed fill ledgers. Python standard library only."""
import argparse
import csv
import io
import random
import statistics
import subprocess
import tempfile
from bisect import bisect_right
from pathlib import Path

SEEDS = (42, 917, 2027, 1234, 4099)
DELAYS = (0, 10, 50, 100, 500, 1000, 5000, 10000)
STRATEGIES = ("join", "skew")
SCENARIOS = ("stationary", "adverse")
METRICS = ("fills", "filled_shares", "fill_pct", "peak_abs_position", "fees_micro",
           "equity_micro", "max_drawdown_micro", "markout_1ms_micro")


def adverse(path, seed, events):
    """A deliberately hostile control. Sweeps predict the next midpoint move."""
    rng = random.Random(seed)
    mid, time = 15000, 0
    with path.open("w", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow("time_us,sequence,action,id,side,type,price,quantity".split(","))
        for i in range(0, events, 4):
            side = rng.choice((1, -1))
            sweep = time + rng.randint(200, 3000)
            writer.writerow([time, i+1, "ADD", i+1, "BUY", "LIMIT", mid-1, 10])
            writer.writerow([time+5, i+2, "ADD", i+2, "SELL", "LIMIT", mid+1, 10])
            writer.writerow([sweep, i+3, "ADD", i+3, "BUY" if side > 0 else "SELL",
                             "MARKET", 0, rng.randint(11, 20)])
            writer.writerow([sweep+25, i+4, "CANCEL", i+1 if side > 0 else i+2, "", "", "", ""])
            mid += side * (3 if rng.randrange(4) else -1)
            time = sweep + 120


def run(binary, args, strategy, delays, trace=None):
    command = [str(binary), *args, "--strategy", strategy,
               "--delay-us", ",".join(map(str, delays)), "--size", "10", "--limit", "50",
               "--fee-micros", "300"]
    if trace is not None:
        command.extend(["--trace", str(trace)])
    result = subprocess.run(command, check=True, text=True, stdout=subprocess.PIPE)
    rows = list(csv.DictReader(io.StringIO(result.stdout)))
    if [int(r["delay_us"]) for r in rows] != list(delays):
        raise ValueError("incomplete delay sweep")
    for row in rows:
        posted, shares = int(row["posted_shares"]), int(row["filled_shares"])
        fees = int(row["fees_micro"])
        pct = row["fill_pct"]
        if (posted and abs(float(pct) - 100 * shares / posted) > 0.00000051) or (not posted and pct):
            raise ValueError("inconsistent fill percentage")
        if not ((int(row["cash_micro"]) + fees) % 10000 == 0 and
                int(row["realized_gross_micro"]) % 10000 == 0 and
                (int(row["equity_micro"]) + fees) % 5000 == 0 and
                0 <= int(row["fills"]) <= shares <= posted and fees == shares * int(row["fee_micros"]) and
                abs(int(row["position"])) <= int(row["peak_abs_position"]) <= int(row["limit"]) and
                int(row["realized_gross_micro"]) + int(row["unrealized_micro"]) - fees ==
                int(row["equity_micro"]) and int(row["marked_shares"]) <= shares):
            raise ValueError("inconsistent backtest totals")
    return rows


def audit(directory, summary):
    """Rebuild cash, inventory, drawdown and net equity independently from fills."""
    pos = cash = peak = max_dd = count = shares = 0
    # Recompute the reporting horizon by binary search on the completed trace.
    # This is independent of the online C++ queue used during replay.
    times, marks, executions = [], [], []
    midpoint = 0
    sampled = []
    stride = max(1, int(summary["events"]) // 400)
    with (directory / "fills.csv").open() as f, (directory / "equity.csv").open() as e:
        fills = csv.DictReader(f)
        fill = next(fills, None)
        for seq, row in enumerate(csv.DictReader(e), 1):
            if seq != int(row["sequence"]):
                raise ValueError("discontinuous equity trace")
            bid, ask = int(row["bid_cents"]), int(row["ask_cents"])
            if bid and ask:
                if bid >= ask:
                    raise ValueError("crossed reference market")
                midpoint = (bid + ask) * 5000
            times.append(int(row["time_us"]))
            marks.append(midpoint)
            if int(row["mark_micro"]) != midpoint:
                raise ValueError("incorrect midpoint")
            while fill and int(fill["sequence"]) == seq:
                q = int(fill["signed_shares"])
                if not q or int(fill["fee_micro"]) != abs(q) * int(summary["fee_micros"]):
                    raise ValueError("invalid execution")
                executions.append((int(fill["fill_us"]), q, int(fill["price_cents"])))
                pos += q
                count += 1
                shares += abs(q)
                cash -= q * int(fill["price_cents"]) * 10000 + abs(q) * int(summary["fee_micros"])
                if (int(fill["position"]) != pos or abs(pos) > int(summary["limit"]) or
                        int(fill["decision_us"]) + int(summary["delay_us"]) != int(fill["arrival_us"]) or
                        int(fill["arrival_us"]) > int(row["time_us"]) or fill["fill_us"] != row["time_us"]):
                    raise ValueError("inconsistent fill or noncausal timing")
                fill = next(fills, None)
            equity = cash + pos * midpoint
            peak = max(peak, equity)
            max_dd = max(max_dd, peak - equity)
            actual = [int(row[k]) for k in ("position", "cash_micro", "equity_micro", "drawdown_micro")]
            if actual != [pos, cash, equity, peak - equity]:
                raise ValueError(f"account mismatch at sequence {seq}")
            if seq == 1 or seq % stride == 0 or seq == int(summary["events"]):
                sampled.append({k: row[k] for k in
                                ("sequence", "time_us", "position", "equity_micro", "drawdown_micro")})
    if (fill or [seq, count, shares, equity, max_dd] != [int(summary[k]) for k in
            ("events", "fills", "filled_shares", "equity_micro", "max_drawdown_micro")]):
        raise ValueError("trace and summary disagree")
    marked = total = 0
    for time, q, price in executions:
        if time + 1000 <= times[-1]:
            marked += abs(q)
            total += q * (marks[bisect_right(times, time + 1000) - 1] - price * 10000)
    expected = f"{total / marked:.6f}" if marked else ""
    if int(summary["marked_shares"]) != marked or summary["markout_1ms_micro"] != expected:
        raise ValueError("1 ms markout mismatch")
    return sampled


def summarize(rows):
    for scenario in SCENARIOS:
        for strategy in STRATEGIES:
            for delay in DELAYS:
                group = [r for r in rows if (r["scenario"], r["strategy"], int(r["delay_us"])) ==
                         (scenario, strategy, delay)]
                if sorted(int(r["tape_seed"]) for r in group) != sorted(SEEDS):
                    raise ValueError("incomplete paired trials")
                medians = {}
                for key in METRICS:
                    values = [float(r[key]) for r in group if r[key] != ""]
                    medians[key] = statistics.median(values) if len(values) == len(group) else ""
                yield dict(scenario=scenario, strategy=strategy, delay_us=delay, **medians)


def write(path, rows):
    with path.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def study(binary, destination, events):
    rows, traces = [], []
    destination.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        for scenario in SCENARIOS:
            for seed in SEEDS:
                if scenario == "adverse":
                    path = root / "flow.csv"
                    adverse(path, seed, events)
                    args = ["--csv", str(path)]
                else:
                    args = ["--events", str(events), "--seed", str(seed)]
                for strategy in STRATEGIES:
                    sweep = run(binary, args, strategy, DELAYS)
                    rows.extend(dict(scenario=scenario, tape_seed=seed, **r) for r in sweep)
                    # Preselected trace, never chosen based on performance.
                    if seed == SEEDS[0] and strategy == "join":
                        trace = root / scenario
                        repeat = run(binary, args, strategy, [100], trace)[0]
                        if repeat != sweep[DELAYS.index(100)]:
                            raise ValueError("traced replay diverged")
                        traces.extend(dict(scenario=scenario, **point) for point in audit(trace, repeat))
    write(destination / "trials.csv", rows)
    write(destination / "medians.csv", list(summarize(rows)))
    write(destination / "paths.csv", traces)
    print(f"{len(rows)} trials, {sum(int(r['events']) for r in rows):,} replayed events, "
          f"{len(SEEDS)*len(SCENARIOS)*events:,} input rows across distinct tapes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=Path("build-release/book_backtest"))
    parser.add_argument("--events", type=int, default=100000)
    parser.add_argument("--out", type=Path, required=True, help="new results directory")
    opts = parser.parse_args()
    if not 1000 <= opts.events <= 1000000 or opts.events % 4:
        parser.error("use 1000 to 1000000 events in multiples of 4")
    study(opts.binary.resolve(), opts.out, opts.events)
