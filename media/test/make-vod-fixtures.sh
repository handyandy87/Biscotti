#!/bin/sh -e
# Makes vod-file-test's media: 4 s of a small test picture with two audio tracks in MP4, AAC in
# English and AC-3 in French, once with the first marked the default and once with the second, the
# same picture in MPEG-TS with AAC, with MPEG-1 Layer II (stream type 0x03) and with MPEG-2 Layer
# III at 24 kHz (0x04), 4 s of each audio codec as a bare file for the packed audio segments, and
# 20 s of 720p at a steady 6 Mbit/s for the throttled read check, and the picture in Matroska with
# two AAC tracks, the second the default, and with 5.1 AC-3. Needs an ffmpeg with libx264 and
# libmp3lame.
#   FFMPEG=<ffmpeg> make-vod-fixtures.sh <folder>
ffmpeg=${FFMPEG:-ffmpeg}
out=${1:?folder}
mkdir -p "$out"

picture="testsrc2=size=160x90:rate=10:duration=4"
video="-c:v libx264 -profile:v main -preset fast -b:v 40k -g 10 -bf 2"

# two <name> <the default audio track, 0 or 1>
two() {
    "$ffmpeg" -v error -y -f lavfi -i "$picture" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=4" \
        -f lavfi -i "sine=frequency=880:sample_rate=48000:duration=4" -map 0 -map 1 -map 2 $video \
        -c:a:0 aac -b:a:0 64k -c:a:1 ac3 -b:a:1 96k -metadata:s:a:0 language=eng -metadata:s:a:1 language=fra \
        -disposition:a:0 "$([ "$2" = 0 ] && echo default || echo 0)" \
        -disposition:a:1 "$([ "$2" = 1 ] && echo default || echo 0)" -movflags +faststart "$out/$1"
}

two two-audio.mp4 0
two two-audio-second.mp4 1
"$ffmpeg" -v error -y -f lavfi -i "$picture" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=4" $video \
    -c:a aac -b:a 64k -f mpegts "$out/h264-aac.ts"
"$ffmpeg" -v error -y -f lavfi -i "$picture" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=4" $video \
    -c:a mp2 -b:a 128k -ac 2 -f mpegts "$out/h264-mp2.ts"
"$ffmpeg" -v error -y -f lavfi -i "$picture" -f lavfi -i "sine=frequency=440:sample_rate=24000:duration=4" $video \
    -c:a libmp3lame -b:a 32k -ac 1 -f mpegts "$out/h264-mp3-lsf.ts"
tone="sine=frequency=440:sample_rate=48000:duration=4"
"$ffmpeg" -v error -y -f lavfi -i "$tone" -c:a aac -b:a 64k -f adts "$out/tone.aac"
"$ffmpeg" -v error -y -f lavfi -i "$tone" -c:a mp2 -b:a 128k -ac 2 -f mp2 "$out/tone.mp2"
"$ffmpeg" -v error -y -f lavfi -i "sine=frequency=440:sample_rate=24000:duration=4" -c:a libmp3lame -b:a 32k -ac 1 \
    -write_xing 0 -id3v2_version 0 -f mp3 "$out/tone-lsf.mp3"
"$ffmpeg" -v error -y -f lavfi -i "$tone" -c:a ac3 -b:a 96k -f ac3 "$out/tone.ac3"
"$ffmpeg" -v error -y -f lavfi -i "testsrc2=size=1280x720:rate=30:duration=20" \
    -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=20" -c:v libx264 -preset veryfast -b:v 6M -minrate 6M \
    -maxrate 6M -bufsize 3M -x264-params nal-hrd=cbr -g 60 -c:a aac -b:a 128k -movflags +faststart "$out/six-mbit.mp4"
"$ffmpeg" -v error -y -f lavfi -i "$picture" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=4" \
    -f lavfi -i "sine=frequency=880:sample_rate=48000:duration=4" -map 0 -map 1 -map 2 $video \
    -c:a aac -b:a 64k -metadata:s:a:0 language=eng -metadata:s:a:1 language=fra \
    -disposition:a:0 0 -disposition:a:1 default "$out/two-aac.mkv"
"$ffmpeg" -v error -y -f lavfi -i "$picture" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=4" $video \
    -c:a ac3 -b:a 192k -ac 6 "$out/surround.mkv"
