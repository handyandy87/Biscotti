#!/bin/sh
# Runs the cases through macOS's jsc with its regexp JIT on and compares it with reference.txt,
# checks the comparison fails on a reference with one offset changed, then runs them through its
# Yarr interpreter, which has to fail only on the case-insensitive U+017F, U+0130 and U+0131
# patterns, since it pairs those with S, i and I.
#   regexp/run-mac.sh [path to jsc]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
jsc=${1:-/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/Helpers/jsc}
out=${TMPDIR:-/tmp}/regexp-cases.$$
mkdir -p "$out"
trap 'rm -rf "$out"' EXIT
c++ -std=c++17 -O1 -Wall -Wextra -o "$out/compare" "$here/compare.cpp"
"$jsc" --useBaselineJIT=false --useDFGJIT=false --useFTLJIT=false "$here/runner.js" "$here/mac-driver.js" -- "$here/regexps.jsonl" > "$out/run.txt"
"$out/compare" "$here/reference.txt" "$out/run.txt" | tail -1

# The first match offset on the first result line, bumped by one.
awk 'BEGIN { done = 0 } !done && /^[0-9]+\.[0-9]+ [0-9]+-[0-9]+/ { split($2, a, "-"); $2 = (a[1] + 1) "-" a[2]; done = 1 } { print }' "$here/reference.txt" > "$out/wrong.txt"
if "$out/compare" "$out/wrong.txt" "$out/run.txt" > "$out/wrong-report.txt"; then
    echo "a wrong reference passed" >&2
    exit 1
fi
grep MISMATCH "$out/wrong-report.txt" | head -1

"$jsc" --useJIT=false --useRegExpJIT=false "$here/runner.js" "$here/mac-driver.js" -- "$here/regexps.jsonl" > "$out/interp.txt"
if "$out/compare" "$here/reference.txt" "$out/interp.txt" > "$out/interp-report.txt"; then
    echo "the interpreter passed the U+017F, U+0130 and U+0131 cases" >&2
    exit 1
fi
if grep "^MISMATCH" "$out/interp-report.txt" | grep -v -e ' /ſ' -e ' /ı/' -e ' /İ/' >&2; then
    echo "the interpreter differs from the reference on another pattern" >&2
    exit 1
fi
echo "regexp cases: the interpreter fails $(grep -c "^MISMATCH" "$out/interp-report.txt") patterns, all U+017F, U+0130 or U+0131"
echo "regexp cases: the regexp JIT matches its reference, a wrong reference fails"
