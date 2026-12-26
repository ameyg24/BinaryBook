#!/usr/bin/env bash
# Build the same profiling harness against two committed versions of the engine.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d "${TMPDIR:-/tmp}/binarybook-profile.XXXXXX")
echo "Writing profiles to $out"
profile_tree() {
    local name=$1 ref=$2 root="$out/$1"
    mkdir "$root"
    git rev-parse --verify "$ref^{commit}" > "$root.sha"
    git archive "$ref" | tar -x -C "$root"
    cp bench/profile.cpp "$root/bench/profile.cpp"
    if ! grep -q 'add_executable(book_profile ' "$root/CMakeLists.txt"; then
        printf '\nadd_executable(book_profile bench/profile.cpp)\ntarget_link_libraries(book_profile PRIVATE replay)\n' >> "$root/CMakeLists.txt"
    fi
    cmake -S "$root" -B "$root/build" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$root/build" --target book_profile --parallel
}
profile_tree baseline "${1:-4d032be}"
profile_tree optimized "${2:-c1ee4b6}"
for name in baseline optimized; do
    "$out/$name/build/book_profile" > "$out/profile_$name.csv"
done
python3 bench/profile_report.py "$out"
