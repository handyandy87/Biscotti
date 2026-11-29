#!/bin/sh
# A compiler launcher: cold-os.sh <the rest of the launcher and the compiler> <arguments>. Runs the
# rest as it is, with -Os added last (after the -O2 the engine builds with) when the file it compiles
# is only code from the folders in cold-dirs.txt. A unified source counts as cold when every file it
# includes is. COLD_OS_LOG, if set, gets a "cold" or "hot" line per WebCore file, for sizes.
here=$(cd "$(dirname "$0")" && pwd)
dirs=${COLD_OS_DIRS:-$here/cold-dirs.txt}

source=
previous=
for argument in "$@"; do
    [ "$previous" = -c ] && source=$argument
    previous=$argument
done

cold=
case $source in
*/WebCore/*)
    # The files the compile reads: the unified source's includes, or the file itself.
    case $(basename "$source") in
    UnifiedSource*) files=$(sed -n 's/^#include "\(.*\)"$/\1/p' "$source" 2> /dev/null) ;;
    *) files=$source ;;
    esac
    cold=1
    [ -n "$files" ] || cold=
    for file in $files; do
        match=
        while IFS= read -r dir; do
            case $dir in '' | '#'*) continue ;; esac
            case $file in */Source/WebCore/"$dir"/*) match=1 ;; esac
        done < "$dirs"
        [ -n "$match" ] || { cold=; break; }
    done
    if [ -n "${COLD_OS_LOG:-}" ]; then
        if [ -n "$cold" ]; then echo "cold $source" >> "$COLD_OS_LOG"; else echo "hot $source" >> "$COLD_OS_LOG"; fi
    fi
    ;;
esac

if [ -n "$cold" ]; then
    exec "$@" -Os
fi
exec "$@"
