#!/bin/sh
# Runs the cases through macOS's jsc with its JIT off, with its JIT on, and with the JIT at the low
# thresholds the console run uses, and compares each run with reference.txt. Then checks the
# comparison fails on a reference with one value changed.
#   jscases/run-mac.sh [path to jsc]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
jsc=${1:-/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/Helpers/jsc}
out=${TMPDIR:-/tmp}/js-jscases.$$
mkdir -p "$out"
trap 'rm -rf "$out"' EXIT
c++ -std=c++17 -O1 -Wall -Wextra -o "$out/compare" "$here/compare.cpp"
names=$(cd "$here/scripts" && find . -name '*.js' | sed 's|^\./||' | LC_ALL=C sort)

for mode in interp jit jit-low; do
    case $mode in
        interp) flags=--useJIT=false ;;
        jit) flags= ;;
        jit-low) flags="--thresholdForJITAfterWarmUp=10 --thresholdForJITSoon=10" ;;
    esac
    # shellcheck disable=SC2086
    "$jsc" $flags "$here/runner.js" "$here/mac-driver.js" -- "$here/scripts" $names > "$out/$mode.txt"
    "$out/compare" "$here/reference.txt" "$out/$mode.txt" "$mode" > "$out/$mode-report.txt" || {
        grep MISMATCH "$out/$mode-report.txt" | head -20 >&2
        tail -1 "$out/$mode-report.txt" >&2
        exit 1
    }
    tail -1 "$out/$mode-report.txt"
done

# The first record's value with a 0 put in front.
awk 'NR == 1 { sub(/ /, " 0") } { print }' "$here/reference.txt" > "$out/wrong.txt"
if "$out/compare" "$out/wrong.txt" "$out/interp.txt" interp > "$out/wrong-report.txt"; then
    echo "a wrong reference passed" >&2
    exit 1
fi
grep MISMATCH "$out/wrong-report.txt" | head -1
echo "js cases: three runs match the reference, and a wrong reference fails"
