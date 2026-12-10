#!/usr/bin/env bash
# Compares Ijr++ (via ijr-compile -> C++ -> g++) against equivalent hand-written
# C++, on identical algorithms. Both are built with -O2.
set -e
cd "$(dirname "$0")/.."

IJRC=./ijr-compile
CXXFLAGS="-std=c++17 -O2"

best_ms() {  # $@ = command to run; prints best-of-5 wall time in ms
    local best=999999999
    for _ in 1 2 3 4 5; do
        local s e ms
        s=$(date +%s%N); "$@" >/dev/null 2>&1; e=$(date +%s%N)
        ms=$(( (e - s) / 1000000 ))
        (( ms < best )) && best=$ms
    done
    echo "$best"
}

now_ms() { local s e; s=$(date +%s%N); "$@" >/dev/null 2>&1; e=$(date +%s%N); echo $(( (e - s) / 1000000 )); }

printf "%-14s %9s %9s %7s  %-10s %s\n" "benchmark" "ijr ms" "cpp ms" "ratio" "checksum" "ok"
for f in benchmarks/*.ijr; do
    name=$(basename "$f" .ijr)
    $IJRC "$f" -o "/tmp/bench_${name}_ijr" --no-cache >/dev/null 2>&1
    g++ $CXXFLAGS "benchmarks/${name}.cpp" -o "/tmp/bench_${name}_cpp"

    ci=$(/tmp/bench_${name}_ijr)
    cc=$(/tmp/bench_${name}_cpp)

    ti=$(best_ms "/tmp/bench_${name}_ijr")
    tc=$(best_ms "/tmp/bench_${name}_cpp")
    ratio=$(awk "BEGIN{printf \"%.2f\", ($ti>0?$ti:1)/($tc>0?$tc:1)}")

    ok=$([ "$ci" = "$cc" ] && echo "match" || echo "DIFF")
    printf "%-14s %9s %9s %7s  %-10s %s\n" "$name" "$ti" "$tc" "${ratio}x" "$ci" "$ok"
done

echo
echo "compile time (cold, includes front-end + g++ for Ijr++):"
for f in benchmarks/*.ijr; do
    name=$(basename "$f" .ijr)
    ci=$(now_ms $IJRC "$f" -o "/tmp/bench_${name}_ijr" --no-cache)
    cc=$(now_ms g++ $CXXFLAGS "benchmarks/${name}.cpp" -o "/tmp/bench_${name}_cpp")
    printf "  %-14s ijr %5s ms   cpp %5s ms\n" "$name" "$ci" "$cc"
done
