#!/bin/sh
# Reads ffmpeg-sets.txt for build.sh and the Makefile:
#
#   ffmpeg-sets.sh configure              the full set as FFmpeg configure flags
#   ffmpeg-sets.sh sets                   every set's name, one a line
#   ffmpeg-sets.sh names <set> <kind>     a set's decoders, demuxers or parsers, comma separated
#
# Fails on a line that doesn't parse, or a set that names something the full set doesn't.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
exec awk -v action="${1:-}" -v want="${2:-}" -v want_kind="${3:-}" '
BEGIN {
    kinds[1] = "decoder"
    kinds[2] = "demuxer"
    kinds[3] = "parser"
}
function fail(msg) {
    print "ffmpeg-sets.txt: " msg > "/dev/stderr"
    bad = 1
    exit 1
}
{
    sub(/#.*/, "")
    if (NF == 0)
        next
    if ($1 in seen)
        fail("set " $1 " is there twice")
    seen[$1] = 1
    order[++count] = $1
    kind = ""
    for (i = 2; i <= NF; i++) {
        if ($i ~ /:$/) {
            kind = substr($i, 1, length($i) - 1)
            if (kind != "decoder" && kind != "demuxer" && kind != "parser")
                fail("line " NR ": " $i " is not decoder:, demuxer: or parser:")
        } else if (kind == "") {
            fail("line " NR ": " $i " comes before any decoder:, demuxer: or parser:")
        } else {
            list[$1, kind] = list[$1, kind] (list[$1, kind] == "" ? "" : ",") $i
        }
    }
}
END {
    if (bad)
        exit 1
    if (!("full" in seen))
        fail("no full set")
    for (k = 1; k <= 3; k++) {
        n = split(list["full", kinds[k]], names, ",")
        for (i = 1; i <= n; i++)
            full[kinds[k], names[i]] = 1
    }
    for (s = 1; s <= count; s++)
        for (k = 1; k <= 3; k++) {
            n = split(list[order[s], kinds[k]], names, ",")
            for (i = 1; i <= n; i++)
                if (!((kinds[k], names[i]) in full))
                    fail(order[s] " names " kinds[k] " " names[i] ", which the full set does not")
        }
    if (action == "configure") {
        flags = ""
        for (k = 1; k <= 3; k++)
            if (list["full", kinds[k]] != "")
                flags = flags (flags == "" ? "" : " ") "--enable-" kinds[k] "=" list["full", kinds[k]]
        print flags
    } else if (action == "sets") {
        for (s = 1; s <= count; s++)
            print order[s]
    } else if (action == "names") {
        if (!(want in seen) || (want_kind != "decoder" && want_kind != "demuxer" && want_kind != "parser"))
            fail("no set " want ", or " want_kind " is not decoder, demuxer or parser")
        print list[want, want_kind]
    } else {
        fail("usage: ffmpeg-sets.sh configure | sets | names <set> <kind>")
    }
}
' "$here/ffmpeg-sets.txt"
