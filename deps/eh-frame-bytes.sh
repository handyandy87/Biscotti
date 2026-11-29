#!/bin/sh
# Prints the .eh_frame bytes the given archives and objects carry between them. A file that isn't
# there counts 0. Exits 1 with nothing printed when the size tool is missing or fails.
size=${DEVKITPRO:-/opt/devkitpro}/devkitPPC/bin/powerpc-eabi-size
[ -x "$size" ] || { echo "eh-frame-bytes: no $size" >&2; exit 1; }
total=0
for file; do
    [ -f "$file" ] || continue
    report=$("$size" -A "$file") || { echo "eh-frame-bytes: size failed on $file" >&2; exit 1; }
    bytes=$(printf '%s\n' "$report" | awk '$1 == ".eh_frame" { s += $2 } END { print s + 0 }')
    total=$((total + bytes))
done
echo "$total"
