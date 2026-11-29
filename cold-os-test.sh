#!/bin/sh
# cold-os.sh against fake compiles. make cold-os-test runs it.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
failures=0

printf 'inspector\n# a comment\n\nModules/indexeddb\n' > "$work/dirs"
mkdir -p "$work/Source/WebCore/inspector" "$work/Source/WebCore/Modules/indexeddb" "$work/Source/WebCore/dom" "$work/out/WebCore/DerivedSources/unified-sources"
printf '#include "%s/Source/WebCore/inspector/A.cpp"\n#include "%s/Source/WebCore/Modules/indexeddb/B.cpp"\n' "$work" "$work" > "$work/out/WebCore/DerivedSources/unified-sources/UnifiedSource-cold.cpp"
printf '#include "%s/Source/WebCore/inspector/A.cpp"\n#include "%s/Source/WebCore/dom/C.cpp"\n' "$work" "$work" > "$work/out/WebCore/DerivedSources/unified-sources/UnifiedSource-mixed.cpp"
: > "$work/out/WebCore/DerivedSources/unified-sources/UnifiedSource-empty.cpp"

# The compile line's tail, as the fake compiler got it, for a file.
run() {
    COLD_OS_DIRS=$work/dirs COLD_OS_LOG=$work/log "$here/cold-os.sh" echo fakegcc -O2 -o x.o -c "$1"
}
expect() {
    if [ "$1" != "$2" ]; then
        echo "FAIL $3: got '$1', want '$2'"
        failures=$((failures + 1))
    fi
}

expect "$(run "$work/out/WebCore/DerivedSources/unified-sources/UnifiedSource-cold.cpp" | grep -c ' -Os$')" 1 "a unified source of cold folders gets -Os"
expect "$(run "$work/out/WebCore/DerivedSources/unified-sources/UnifiedSource-mixed.cpp" | grep -c ' -Os')" 0 "a mixed unified source stays as it was"
expect "$(run "$work/out/WebCore/DerivedSources/unified-sources/UnifiedSource-empty.cpp" | grep -c ' -Os')" 0 "a unified source that includes nothing stays as it was"
expect "$(run "$work/Source/WebCore/inspector/A.cpp" | grep -c ' -Os$')" 1 "a cold file by itself gets -Os"
expect "$(run "$work/Source/WebCore/dom/C.cpp" | grep -c ' -Os')" 0 "a hot file stays as it was"
expect "$(run "$work/Source/JavaScriptCore/x.cpp" | grep -c ' -Os')" 0 "JavaScriptCore stays as it was"
expect "$(run "$work/Source/WebCore/Modules/indexeddb2/D.cpp" | grep -c ' -Os')" 0 "a folder name that only starts the same stays as it was"
expect "$(COLD_OS_DIRS=$work/dirs "$here/cold-os.sh" echo fakegcc -c "$work/Source/WebCore/inspector/A.cpp" | head -1)" "fakegcc -c $work/Source/WebCore/inspector/A.cpp -Os" "the -Os goes last"
expect "$(grep -c '^cold ' "$work/log")" 2 "the log counts the cold files"
expect "$(grep -c '^hot ' "$work/log")" 4 "the log counts the hot files"

if [ "$failures" -ne 0 ]; then
    exit 1
fi
echo "cold-os ok"
