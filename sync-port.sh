#!/bin/sh
# Writes the port as it stands in src/webkitty back into this folder: files the port adds go to
# port/, edits to webkitty's own files go to webkitty.patch. A file that's in port/ is always
# taken whole from there, even when it replaces one of webkitty's (the top-level CMakeLists.txt).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tree="$here/src/webkitty"
[ -d "$tree/.git" ] || { echo "no webkitty checkout in src/, run fetch.sh" >&2; exit 1; }

git -C "$tree" ls-files --others --exclude-standard | while IFS= read -r path; do
    mkdir -p "$here/port/$(dirname "$path")"
    cp "$tree/$path" "$here/port/$path"
done

excludes=$(cd "$here/port" && find . -type f | sed 's|^\./|:(exclude)|')
# shellcheck disable=SC2086
git -C "$tree" diff --no-color -- . $excludes > "$here/webkitty.patch"

echo "port/: $(cd "$here/port" && find . -type f | wc -l | tr -d ' ') files, webkitty.patch: $(grep -c '^diff --git' "$here/webkitty.patch") files changed"
