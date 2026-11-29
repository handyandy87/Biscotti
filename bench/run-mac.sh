#!/bin/sh
# The console run on the Mac, for comparison: the suite, then the scripts in <dir>/order.txt,
# on the CLoop jsc from build/jsc-native and on macOS's own JavaScriptCore with and without its JIT.
#   bench/run-mac.sh <dir with order.txt>
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$(dirname "$here")
dir=${1:?the scripts folder}
system_jsc=/System/Library/Frameworks/JavaScriptCore.framework/Versions/A/Helpers/jsc

files=""
while IFS= read -r line; do
    case "$line" in ''|'#'*) continue ;; esac
    files="$files $dir/$line"
done < "$dir/order.txt"

cd "$top"
echo "== CLoop, this tree ($(uname -m))"
build/jsc-native/bin/jsc bench/run-jsc.js -- 1 $files
if [ -x "$system_jsc" ]; then
    echo "== macOS JavaScriptCore, LLInt only (--useJIT=false)"
    "$system_jsc" --useJIT=false bench/run-jsc.js -- 1 $files
    echo "== macOS JavaScriptCore, JIT"
    "$system_jsc" bench/run-jsc.js -- 1 $files
fi
