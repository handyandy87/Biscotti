#!/bin/sh -e
# Makes ffmpeg-backend-test's --made files: video-tail.mp4, 4 s of a 10 fps test picture over 3 s
# of AAC, so the video runs a second past the sound, and long-gop.mp4, 8 s of 30 fps noise at
# 8 Mbit/s with one keyframe, so what comes after it passes a 1 MB cap, and tail.m3u8, the first as
# a TS VOD for video-tail-test. Needs an ffmpeg with libx264.
#   FFMPEG=<ffmpeg> make-tail-fixtures.sh <folder>
ffmpeg=${FFMPEG:-ffmpeg}
out=${1:?folder}
mkdir -p "$out"
"$ffmpeg" -v error -y -f lavfi -i "testsrc2=size=320x180:rate=10:duration=4" \
    -c:v libx264 -profile:v main -preset fast -b:v 100k -g 10 -bf 0 -x264-params aud=1 "$out/tail.h264"
# Put a CC1 paint-on command and HI just after the last picture's delimiter.
python3 - "$out/tail.h264" <<'PY'
from pathlib import Path
import sys
path = Path(sys.argv[1])
video = path.read_bytes()
at = video.rindex(b"\x00\x00\x01\x09") + 5
sei = bytes.fromhex("00000001 06 04 11 b50031 47413934 03 42 ff fc9429 fcc849 ff 80")
path.write_bytes(video[:at] + sei + video[at:])
PY
"$ffmpeg" -v error -y -r 10 -i "$out/tail.h264" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=3" \
    -c:v copy -c:a aac -b:a 64k -movflags +faststart "$out/video-tail.mp4"
"$ffmpeg" -v error -y -f lavfi -i "nullsrc=size=640x360:rate=30:duration=8,geq=random(1)*255:128:128" \
    -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=8" -c:v libx264 -profile:v main -preset ultrafast \
    -b:v 8M -maxrate 8M -bufsize 8M -g 1000 -keyint_min 1000 -sc_threshold 0 -bf 0 -c:a aac -b:a 64k -movflags +faststart \
    "$out/long-gop.mp4"
"$ffmpeg" -v error -y -i "$out/video-tail.mp4" -c copy -f hls -hls_time 2 -hls_playlist_type vod -hls_list_size 0 \
    -hls_segment_type mpegts -hls_segment_filename "$out/tail-%d.ts" "$out/tail.m3u8"
