"""Test marketable replacements without modifying the published benchmark inputs."""
import csv
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "bench"))
import index_study as study


def run(control, candidate, out):
    # Choose the replacement price on either side of the midpoint. The order
    # keeps its original side, and the reference model still generates the tape.
    source = Path("bench/Replay.cpp").read_text()
    if source.count("price(o.side)") != 1:
        raise ValueError("expected one replacement price draw")
    cxx = [os.getenv("CXX", "c++"), "-O3", "-DNDEBUG", "-std=c++20", "-Iinclude", "-Ibench"]
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        generator = root / "mixed.cpp"
        generator.write_text(source.replace("price(o.side)", "price(side)"))
        obj = root / "mixed.o"
        subprocess.run([*cxx, "-c", generator, "-o", obj], check=True)
        builds = [("control", root / "control"), ("candidate", root / "candidate")]
        profiles = []
        for (_, build), library in zip(builds, (control, candidate)):
            build.mkdir()
            for name, src in (("profile", "results/reprice/profile.cpp"),
                              ("book_reuse", "bench/benchmark.cpp")):
                subprocess.run([*cxx, "-DBINARYBOOK_REUSE", src, obj, library / "libbook.a",
                                "-o", build / name], check=True)
            profiles.append(study.run(build, "profile", "--short"))
        if profiles[0] != profiles[1] or int(profiles[0][0]["crossing"]) == 0:
            raise ValueError("mixed event profiles diverged or never crossed")
        rows = []
        for tag, build in study.pairs(builds, 6):
            trial, = study.run(build, "book_reuse", 1000000, 1, 42, 128, 32)
            if trial["digest"] != profiles[0][0]["digest"]:
                raise ValueError("timed replay and profile diverged")
            rows.append({**tag, **trial})
        study.check(rows, workload=study.VALUE)
        out.mkdir(parents=True)
        study.save(out / "workload.csv", profiles[0])
        study.save(out / "primary.csv", rows)


def report(directories):
    def read(path):
        with path.open(newline="") as stream:
            return list(csv.DictReader(stream))

    batches = []
    for directory in directories:
        profile, = read(directory / "workload.csv")
        rows = read(directory / "primary.csv")
        if int(profile["crossing"]) == 0 or any(r["digest"] != profile["digest"] for r in rows):
            raise ValueError("expected a matching mixed workload profile")
        batches.append(rows)
    study.check(*batches, workload=study.VALUE)


if __name__ == "__main__" and sys.argv[1:2] == ["--report"]:
    report(map(Path, sys.argv[2:]))
elif __name__ == "__main__":
    run(*map(Path, sys.argv[1:]))
