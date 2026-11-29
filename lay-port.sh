#!/bin/sh
# Lays the port as it stands in this folder over the webkitty already in src/: the tree fetch.sh
# would make, port/ copied in and webkitty.patch applied, but only files whose content differs get
# written, and port files this port doesn't have get deleted, so the next build compiles what
# changed. Switching a checkout to another branch is git switch and then this.
#
#   lay-port.sh       lay it
#   lay-port.sh -n    say what it would write and delete, and change nothing
#   lay-port.sh -f    lay it over edits in src/ that the last lay didn't write
#
# src/ as it was goes to refs/lay-port/before in src/webkitty's repo before anything gets written,
# and refs/lay-port/laid records what was laid. The repo's own index stays at the pinned commit,
# since sync-port.sh reads the port against it.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tree="$here/src/webkitty"
[ -d "$tree/.git" ] || { echo "no webkitty checkout in src/, run fetch.sh" >&2; exit 1; }

dry=
force=
while getopts nf opt; do
    case $opt in
    n) dry=1 ;;
    f) force=1 ;;
    *) echo "usage: $0 [-n] [-f]" >&2; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -eq 0 ] || { echo "usage: $0 [-n] [-f]" >&2; exit 2; }

pin=$(sed -n 's/^webkitty_commit=//p' "$here/fetch.sh")
head=$(git -C "$tree" rev-parse HEAD)
if [ "$head" != "$pin" ]; then
    echo "src/webkitty is at $head, but this port is written against $pin: that takes fetch.sh" >&2
    exit 1
fi
# The folders fetch.sh checks out, from its sparse-checkout command and the lines it continues on.
sparse=$(sed -n '/sparse-checkout set/,/[^\\]$/p' "$here/fetch.sh" | tr -d '\\' | tr '\n' ' ' |
    sed 's/.*sparse-checkout set//' | tr -s ' ' '\n' | sed '/^$/d' | sort)
if [ "$sparse" != "$(git -C "$tree" sparse-checkout list | sort)" ]; then
    echo "src/webkitty doesn't have fetch.sh's folders checked out. This checks them out:" >&2
    echo "  git -C src/webkitty sparse-checkout set" $sparse >&2
    exit 1
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
(cd "$here/port" && find . -type f | sed 's|^\./||' | sort) > "$tmp/port"
index=$(git -C "$tree" rev-parse --path-format=absolute --git-path index)

# git in webkitty's repo on an index file of its own.
git_with() {
    index_file=$1
    shift
    GIT_INDEX_FILE=$index_file git -C "$tree" "$@"
}

laid=$(git -C "$tree" rev-parse -q --verify 'refs/lay-port/laid^{tree}' || true)
last=$(git -C "$tree" log -1 --format=%s refs/lay-port/laid 2>/dev/null |
    sed -n 's/^laid from \([0-9a-f]*\).*/\1/p')

# Port files, this port's and the ones the last lay added, which go into a snapshot even where
# webkitty ignores their names or they're outside the sparse checkout.
{
    cat "$tmp/port"
    if [ -n "$laid" ]; then
        git -C "$tree" diff-tree -r --name-only --diff-filter=A "$pin" "$laid"
    fi
} | sort -u > "$tmp/ported"

# The tree src/webkitty holds, found through a copy of the repo's index, whose file times mean
# only files that changed get read: changed and new files and port files go in, and files the
# sparse checkout leaves out stay as they are.
snapshot() {
    cp -p "$index" "$tmp/$1"
    {
        git_with "$tmp/$1" ls-files -z -m -o --exclude-standard
        while IFS= read -r path; do
            if [ -f "$tree/$path" ]; then printf '%s\0' "$path"; fi
        done < "$tmp/ported"
    } | git_with "$tmp/$1" update-index -z --add --remove --stdin
    git_with "$tmp/$1" write-tree --missing-ok
}

# The tree fetch.sh would lay: webkitty at the pinned commit, the patch applied, port/ over it.
git_with "$tmp/want" read-tree "$pin"
git_with "$tmp/want" apply --cached "$here/webkitty.patch"
while IFS= read -r path; do
    mode=100644
    if [ -x "$here/port/$path" ]; then mode=100755; fi
    printf '%s %s\t%s\n' "$mode" "$(git -C "$tree" hash-object -w -- "$here/port/$path")" "$path"
done < "$tmp/port" | git_with "$tmp/want" update-index --index-info
want=$(git_with "$tmp/want" write-tree --missing-ok)

have=$(snapshot have)

if [ "$have" != "$want" ] && [ "$have" != "$laid" ] && [ -z "$force" ]; then
    if [ -n "$laid" ]; then
        echo "src/webkitty has changes the last lay didn't write:" >&2
        git -C "$tree" diff-tree -r --name-only "$laid" "$have" | sed 's/^/  /' >&2
    else
        echo "src/webkitty doesn't match the port here, and no lay is on record to tell" >&2
        echo "edits made in it from another branch's port:" >&2
        git -C "$tree" diff-tree -r --name-only "$have" "$want" | sed 's/^/  /' >&2
    fi
    echo "make port saves edits into port/ and webkitty.patch. -f lays over them, and" >&2
    echo "src/ as it is goes to refs/lay-port/before first." >&2
    exit 1
fi

outer=$(git -C "$here" rev-parse HEAD)
if [ -n "$(git -C "$here" status --porcelain -- port webkitty.patch)" ]; then
    outer="$outer with uncommitted changes to the port"
fi

if [ "$have" = "$want" ]; then
    echo "src/webkitty already matches the port here"
else
    git -C "$tree" diff-tree -r --name-status "$have" "$want" > "$tmp/changes"
    if [ -n "$dry" ]; then
        echo "would write (A, M) and delete (D):"
    else
        msg="src/webkitty before laying $outer"
        before=$(git -C "$tree" commit-tree "$have" -p "$pin" -m "$msg")
        git -C "$tree" update-ref --create-reflog -m "$msg" refs/lay-port/before "$before"
        grep -v '^D' "$tmp/changes" | cut -f2- > "$tmp/write"
        if [ -s "$tmp/write" ]; then
            git_with "$tmp/want" checkout-index -f --stdin < "$tmp/write"
        fi
        grep '^D' "$tmp/changes" | cut -f2- | while IFS= read -r path; do
            rm -f "$tree/$path"
            dir=$(dirname "$path")
            while [ "$dir" != . ] && rmdir "$tree/$dir" 2>/dev/null; do dir=$(dirname "$dir"); done
        done
        if [ "$(snapshot check)" != "$want" ]; then
            echo "src/webkitty doesn't match the port after laying it" >&2
            exit 1
        fi
        echo "wrote (A, M) and deleted (D):"
    fi
    sed 's/^/  /' "$tmp/changes" | tr '\t' ' '
fi

if [ -z "$dry" ]; then
    record=$(git -C "$tree" commit-tree "$want" -p "$pin" -m "laid from $outer")
    git -C "$tree" update-ref --create-reflog -m "laid from $outer" refs/lay-port/laid "$record"
fi

# make only runs deps/build.sh and icu/build.sh when a library they build is missing.
if [ -n "$last" ] && git -C "$here" cat-file -e "$last^{commit}" 2>/dev/null; then
    changed=$(git -C "$here" diff --relative --name-only "$last" -- deps icu fetch.sh)
    if [ -n "$changed" ]; then
        echo "changed since the last lay, which make doesn't rebuild for:"
        echo "$changed" | sed 's/^/  /'
    fi
fi

# CMake keeps an option's cached value over a new default from the port.
cache="$here/build/jsc-wiiu/CMakeCache.txt"
if [ -f "$cache" ]; then
    option='^[[:space:]]*WEBKIT_OPTION_DEFAULT_PORT_VALUE\(([A-Z0-9_]+) [A-Z]+ (ON|OFF)\).*'
    git -C "$tree" cat-file blob "$want:Source/cmake/OptionsWiiU.cmake" |
        sed -En "s/$option/\1 \2/p" |
        while read -r name value; do
            cached=$(sed -n "s/^$name:BOOL=//p" "$cache")
            if [ -n "$cached" ] && [ "$cached" != "$value" ]; then
                echo "build/jsc-wiiu has $name cached as $cached and the port says $value:"
                echo "  cmake -U $name build/jsc-wiiu"
            fi
        done
fi
