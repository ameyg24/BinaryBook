#!/usr/bin/env bash
# Compare two committed trees. Do not disturb the checkout or overwrite published runs.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d "${TMPDIR:-/tmp}/binarybook.XXXXXX")
echo "Writing results to $out"
build_tree() {
    local name=$1 ref=$2
    git rev-parse --verify "$ref^{commit}" > "$out/$name.sha"
    mkdir "$out/$name"
    git archive "$ref" | tar -x -C "$out/$name"
    cmake -S "$out/$name" -B "$out/$name/build" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$out/$name/build" --parallel
    ctest --test-dir "$out/$name/build" --output-on-failure
}
build_tree baseline "${1:-4d032be}"
build_tree optimized "${2:-HEAD}"
for name in baseline optimized; do
    "$out/$name/build/book_allocations" > "$out/${name}_alloc.csv"
    "$out/$name/build/book_bench" 10000000 5 42 128 > "$out/$name.csv"
done
for name in optimized baseline; do
    "$out/$name/build/book_bench" 1000000 5 917 1024 > "$out/deep_$name.csv"
done
if [[ -x "$out/optimized/build/book_reuse" ]]; then
    bin="$out/optimized/build"
    "$bin/book_reuse" 10000000 5 42 128 > "$out/reuse.csv"
    "$bin/book_reuse" 1000000 5 917 1024 > "$out/deep_reuse.csv"
    "$bin/book_allocations" --reuse > "$out/reuse_alloc.csv"
    "$bin/book_allocations" --primed > "$out/primed_alloc.csv" 2> "$out/priming.txt"
    "$bin/book_pipeline" 1000000 > "$out/pipeline.csv"
    python3 bench/report.py "$out" reuse
fi
python3 bench/report.py "$out"
