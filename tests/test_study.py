"""Exercise both reporting modes and the study audit through the built executable."""
import csv
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET


ROOT = Path(__file__).resolve().parents[1]


def rows(path):
    with path.open() as f:
        return list(csv.DictReader(f))


def render(path, names):
    subprocess.run([sys.executable, ROOT / "backtest/report.py", path], check=True)
    html = (path / "report.html").read_text(encoding="utf-8")
    for name in names:
        source = (path / (name + ".svg")).read_text(encoding="utf-8")
        assert ET.fromstring(source).tag == "{http://www.w3.org/2000/svg}svg"
        assert source in html
    assert html.count("<button ") == len(names)
    assert html.count("of 5 tapes") == (16 if len(names) == 4 else 0)


def smoke(binary, root):
    study = root / "study"
    subprocess.run([sys.executable, ROOT / "backtest/study.py", "--binary", binary,
                    "--events", "1000", "--out", study], check=True)
    trials = rows(study / "trials.csv")
    assert len(trials) == 160 and sum(int(r["events"]) for r in trials) == 160000
    assert len({(r["scenario"], r["tape_seed"], r["strategy"], r["delay_us"])
                for r in trials}) == 160
    assert len(rows(study / "medians.csv")) == 32
    render(study, ["adverse", "stationary", "adverse-path", "stationary-path"])

    trace = root / "single"
    args = [binary, "--csv", ROOT / "examples/market.csv", "--trace", trace]
    result = subprocess.run(args, check=True, capture_output=True, text=True)
    assert result.stdout == (trace / "summary.csv").read_text()
    assert rows(trace / "summary.csv")[0]["equity_micro"] == "97000"
    assert [r["signed_shares"] for r in rows(trace / "fills.csv")] == ["5", "-5"]
    render(trace, ["replay"])
    assert subprocess.run(args, capture_output=True).returncode != 0
    assert result.stdout == (trace / "summary.csv").read_text()
    for extra in (["--delay-us", "1,1"], ["--delay-us", "0,"], ["--fee-micros", "-1"],
                  ["--strategy", "unknown"], ["--events", "50"], ["--trace", ""]):
        assert subprocess.run([binary, "--events", "10", *extra], capture_output=True).returncode != 0


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        smoke(Path(sys.argv[1]).resolve(), Path(temp))
