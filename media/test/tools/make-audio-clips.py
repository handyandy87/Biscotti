#!/usr/bin/env python3
"""Makes the audio layout clips under OUTDIR with an FFmpeg that has the ac3, eac3, aac and pcm_s16le
encoders (FFMPEG, default ffmpeg).

    make-audio-clips.py OUTDIR

Every channel carries its own tone and all channels carry a click at 0.25 s. The tone comes from
the channel's role, so the same frequency follows a channel through any layout:

    FL 440, FR 660, FC 880, LFE 110, BC 1100, SL (or BL in 5.1 and below) 1320, SR (or BR) 1760,
    and in 7.1 BL 1540, BR 1980.

The tones sit at 0.1 and run to the end of the clip, the click is 0.6 and 1 ms wide. The 1+1 clip
needs FFmpeg's AC-3 encoder patched to write acmod 0, which it does when AC3_DUALMONO is set.
"""
import math
import os
import subprocess
import sys

ffmpeg = os.environ.get("FFMPEG", "ffmpeg")
native = ["FL", "FR", "FC", "LFE", "BL", "BR", "FLC", "FRC", "BC", "SL", "SR"]
tones = {"FL": 440, "FR": 660, "FC": 880, "LFE": 110, "BC": 1100, "SL": 1320, "SR": 1760, "BL": 1320, "BR": 1760}
tones71 = dict(tones, BL=1540, BR=1980)
click = "0.6*lt(abs(t-0.25)\\,0.0005)"
seconds = 2
# Tone levels that differ from 0.1. Random bytes in a few bitstreams read as a pictograph to the
# style scan, and a slightly different level gives different bytes.
levels = {"ac3-3-1-lfe": 0.105, "ac3-3-2": 0.11}


def source(channels, rate, table, level=0.1, withClick=True):
    names = sorted(channels, key=native.index)
    exprs = []
    for name in names:
        expr = "%g*sin(2*PI*%d*t)" % (level, table[name])
        if withClick and name != "LFE":
            expr += "+" + click
        exprs.append(expr)
    return "aevalsrc=exprs=%s:c=%s:s=%d:d=%d" % ("|".join(exprs), "+".join(names), rate, seconds)


def run(args, env=None):
    subprocess.run([ffmpeg, "-v", "error", "-y"] + args, check=True, env=dict(os.environ, **(env or {})))


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    ac3 = [
        ("1plus1", ["FL", "FR"], "96k", {"AC3_DUALMONO": "1"}),
        ("1-0", ["FC"], "64k", None),
        ("2-0", ["FL", "FR"], "96k", None),
        ("3-0", ["FL", "FR", "FC"], "128k", None),
        ("2-1", ["FL", "FR", "BC"], "128k", None),
        ("3-1", ["FL", "FR", "FC", "BC"], "128k", None),
        ("2-2", ["FL", "FR", "SL", "SR"], "128k", None),
        ("3-2", ["FL", "FR", "FC", "SL", "SR"], "160k", None),
    ]
    for name, channels, rate, env in ac3:
        for lfe in (False, True):
            if lfe and name == "1plus1":
                continue
            chans = channels + (["LFE"] if lfe else [])
            clip = "ac3-%s%s" % (name, "-lfe" if lfe else "")
            run(["-f", "lavfi", "-i", source(chans, 48000, tones, levels.get(clip, 0.1)), "-c:a", "ac3", "-b:a", rate,
                 os.path.join(out, clip + ".ac3")], env)
    chans = ["FL", "FR", "FC", "LFE", "SL", "SR"]
    run(["-f", "lavfi", "-i", source(chans, 48000, tones), "-c:a", "eac3", "-b:a", "192k",
         os.path.join(out, "eac3-3-2-lfe.eac3")])
    eight = ["FL", "FR", "FC", "LFE", "BL", "BR", "SL", "SR"]
    run(["-f", "lavfi", "-i", source(eight, 48000, tones71), "-c:a", "aac", "-b:a", "256k",
         os.path.join(out, "aac-7-1.m4a")])
    run(["-f", "lavfi", "-i", source(eight, 48000, tones71), "-c:a", "pcm_s16le", os.path.join(out, "pcm-7-1.wav")])
    sweep = "aevalsrc=exprs=0.3*sin(2*PI*(200*t+450*t*t))|0.3*sin(2*PI*(200*t+450*t*t)):c=FL+FR:s=44100:d=%d" % seconds
    run(["-f", "lavfi", "-i", sweep, "-c:a", "aac", "-b:a", "64k", os.path.join(out, "sweep-44100.m4a")])
    run(["-f", "lavfi", "-i", sweep, "-c:a", "pcm_s16le", os.path.join(out, "sweep-44100.wav")])
    one = "aevalsrc=exprs=0.25*sin(2*PI*1000*t)|0.25*sin(2*PI*1000*t):c=FL+FR:s=44100:d=%d" % seconds
    run(["-f", "lavfi", "-i", one, "-c:a", "aac", "-b:a", "64k", os.path.join(out, "tone-44100-1k.m4a")])
    run(["-f", "lavfi", "-i", one, "-c:a", "pcm_s16le", os.path.join(out, "tone-44100-1k.wav")])
    for name, chans in (("level-1-0", ["FC"]), ("level-1-0-lfe", ["FC", "LFE"])):
        expr = "0.25*sin(2*PI*1000*t)" + ("|0" if len(chans) == 2 else "")
        src = "aevalsrc=exprs=%s:c=%s:s=48000:d=%d" % (expr, "+".join(chans), seconds)
        run(["-f", "lavfi", "-i", src, "-c:a", "ac3", "-b:a", "96k", os.path.join(out, name + ".ac3")])


main()
