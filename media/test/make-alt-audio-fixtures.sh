#!/bin/sh -e
# Makes alt-audio-backend-test's media: a 10 fps test picture in two sizes and 32 kHz mono AAC in
# two tones, cut into 2 s segments, each in its own playlist with no audio in the video's. 4 s of
# each as fMP4 and as TS, the TS one's tone as bare ADTS for the test to cut into packed audio, and
# 10 minutes as fMP4 in long/. Needs an ffmpeg with libx264.
#   FFMPEG=<ffmpeg> make-alt-audio-fixtures.sh <folder>
ffmpeg=${FFMPEG:-ffmpeg}
out=${1:?folder}
mkdir -p "$out/long"

# video <folder> <seconds> <size> <name> <fmp4|mpegts> <ext>
video() {
    init=
    [ "$5" = fmp4 ] && init="-hls_fmp4_init_filename $4-init.mp4"
    "$ffmpeg" -v error -y -f lavfi -i "testsrc2=size=$3:rate=10:duration=$2" -c:v libx264 -profile:v main -preset fast \
        -b:v 40k -g 20 -keyint_min 20 -sc_threshold 0 -bf 2 -an -f hls -hls_time 2 -hls_playlist_type vod -hls_list_size 0 \
        -hls_segment_type "$5" $init -hls_segment_filename "$1/$4-%d.$6" "$1/$4.m3u8"
}

# audio <folder> <seconds> <tone> <name> <fmp4|mpegts> <ext>
audio() {
    init=
    [ "$5" = fmp4 ] && init="-hls_fmp4_init_filename $4-init.mp4"
    "$ffmpeg" -v error -y -f lavfi -i "sine=frequency=$3:sample_rate=32000:duration=$2" -c:a aac -b:a 24k -ac 1 -vn \
        -f hls -hls_time 2 -hls_playlist_type vod -hls_list_size 0 -hls_segment_type "$5" $init \
        -hls_segment_filename "$1/$4-%d.$6" "$1/$4.m3u8"
}

video "$out" 4 160x90 v90 fmp4 m4s
video "$out" 4 320x180 v180 fmp4 m4s
audio "$out" 4 1000 en fmp4 m4s
audio "$out" 4 660 de fmp4 m4s
video "$out" 4 160x90 tv90 mpegts ts
audio "$out" 4 1000 ten mpegts ts
"$ffmpeg" -v error -y -f lavfi -i "sine=frequency=1000:sample_rate=32000:duration=4" -c:a aac -b:a 24k -ac 1 -f adts "$out/ten.aac"
video "$out/long" 600 160x90 v90 fmp4 m4s
video "$out/long" 600 320x180 v180 fmp4 m4s
audio "$out/long" 600 1000 en fmp4 m4s
