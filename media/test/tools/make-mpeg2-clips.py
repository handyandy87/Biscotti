#!/usr/bin/env python3
"""Makes MPEG-2 video clips and the md5 of every picture FFmpeg decodes from each, under OUTDIR,
with an FFmpeg that has the mpeg2video and ac3 encoders, the mpegts and vob muxers, the mpeg2video
decoder and the testsrc2, sine and weave filters (FFMPEG, default ffmpeg).

    make-mpeg2-clips.py OUTDIR [--seconds N] [--set small|all]

small is the 480i transport stream and program stream, short. all is 480i, 720p60 and 1080i, each
as a transport stream and a program stream, at the bitrates broadcast and DVD use (6, 12 and
18 Mbit/s), which is what the mpeg2-measure run plays. The picture is a moving test pattern with a
frame counter, made at twice the frame rate and woven into fields for the interlaced clips, so
each field is a different moment. GOP 12 with two B pictures between anchors. Each clip gets an
NAME.framemd5 beside it, from the same FFmpeg decoding the clip with nothing dropped or repeated.

Both sets also get two short transport streams the player has to handle without playing them the
usual way: 422-480i.ts, 480i in 4:2:2, which it refuses, and sizes.ts, 480p and then 720p at the
same frame rate in one stream, with the second part's times after the first's.
"""
import argparse
import os
import subprocess
import sys

ffmpeg = os.environ.get("FFMPEG", "ffmpeg")

# name, width, height, frames a second, interlaced, video bitrate
CLIPS = {
    "480i": (720, 480, "30000/1001", True, "6M"),
    "720p60": (1280, 720, "60000/1001", False, "12M"),
    "1080i": (1920, 1080, "30000/1001", True, "18M"),
    "480p": (720, 480, "30000/1001", False, "1200k"),
    "720p": (1280, 720, "30000/1001", False, "1200k"),
}
MUXERS = {"ts": "mpegts", "vob": "vob"}


def make(outdir, name, container, seconds, bitrate=None, chroma="yuv420p", out=None, offset=None, md5=True):
    width, height, rate, interlaced, rated = CLIPS[name]
    bitrate = bitrate or rated
    num, den = (int(part) for part in rate.split("/"))
    # Interlaced clips come from fields, at twice the frame rate and half the height, and weave puts
    # two of them in a frame.
    source = "testsrc2=size=%dx%d:rate=%d/%d:duration=%s" % (width, height // 2 if interlaced else height, num * (2 if interlaced else 1), den, seconds)
    video = ["-vf", ("weave=first_field=top,setfield=tff,format=" if interlaced else "format=") + chroma]
    codec = ["-c:v", "mpeg2video", "-b:v", bitrate, "-maxrate", bitrate, "-bufsize", "1835008", "-g", "12", "-bf", "2"]
    if interlaced:
        codec += ["-flags", "+ilme+ildct"]
    out = out or os.path.join(outdir, "%s.%s" % (name, container))
    timing = ["-output_ts_offset", offset] if offset else []
    command = [ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i", source,
        "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=%s" % seconds,
        "-map", "0:v", "-map", "1:a"] + video + codec + ["-ac", "2", "-c:a", "ac3", "-b:a", "192k"] + timing + ["-f", MUXERS[container], out]
    subprocess.run(command, check=True)
    if md5:
        framemd5(out)


def framemd5(out):
    # Every picture at the size it was coded, with no scaler put in after a size change.
    md5 = [ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", out, "-map", "0:v:0", "-fps_mode", "passthrough",
        "-noautoscale", "-f", "framemd5", out + ".framemd5"]
    subprocess.run(md5, check=True)
    print("%s: %d bytes" % (out, os.path.getsize(out)))


def odd(outdir):
    make(outdir, "480i", "ts", "0.8", "1200k", chroma="yuv422p", out=os.path.join(outdir, "422-480i.ts"))
    # Two streams back to back, the second's times a second on and its continuity counters carrying
    # on from the first's, so they read as one.
    first = os.path.join(outdir, "sizes-1.part")
    second = os.path.join(outdir, "sizes-2.part")
    make(outdir, "480p", "ts", "0.8", out=first, md5=False)
    make(outdir, "720p", "ts", "0.8", out=second, offset="1", md5=False)
    joined = bytearray()
    counters = {}
    for part in (first, second):
        with open(part, "rb") as data:
            packets = bytearray(data.read())
        os.remove(part)
        for at in range(0, len(packets) - 187, 188):
            pid = (packets[at + 1] & 0x1F) << 8 | packets[at + 2]
            if not packets[at + 3] & 0x10:
                continue
            counter = (counters.get(pid, -1) + 1) & 15
            packets[at + 3] = packets[at + 3] & 0xF0 | counter
            counters[pid] = counter
        joined += packets
    out = os.path.join(outdir, "sizes.ts")
    with open(out, "wb") as data:
        data.write(joined)
    framemd5(out)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("outdir")
    parser.add_argument("--seconds", default="2")
    parser.add_argument("--set", default="all", choices=["small", "all"])
    parser.add_argument("--bitrate", help="overrides every clip's video bitrate")
    args = parser.parse_args()
    os.makedirs(args.outdir, exist_ok=True)
    odd(args.outdir)
    if args.set == "small":
        for container in MUXERS:
            make(args.outdir, "480i", container, "0.8", "1200k")
        return
    for name in ("480i", "720p60", "1080i"):
        for container in MUXERS:
            make(args.outdir, name, container, args.seconds, args.bitrate)


if __name__ == "__main__":
    sys.exit(main())
