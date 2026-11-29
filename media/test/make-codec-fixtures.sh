#!/bin/sh -e
# Makes the Opus, FLAC and Vorbis fixtures in media/test/codecs/: 2 s of a 440 Hz tone, mono (Vorbis
# is stereo, since FFmpeg's encoder takes two channels only), in Ogg,
# as raw FLAC, in MP4, and fragmented for the HLS demuxer (an init and two segments). Needs an
# ffmpeg with the opus, vorbis and flac encoders and the ogg, mp4, flac muxers. Opus and Vorbis are
# FFmpeg's own experimental encoders, so they run with -strict -2. One that does:
#   ./configure --disable-everything --disable-autodetect --disable-doc --enable-ffmpeg \
#     --enable-encoder=aac,flac,opus,vorbis,pcm_s16le --enable-decoder=aac,flac,opus,vorbis,pcm_s16le \
#     --enable-muxer=ogg,opus,flac,mp4,mov,null --enable-demuxer=ogg,flac,mov,lavfi \
#     --enable-parser=aac,opus,vorbis,flac --enable-protocol=file --enable-filter=sine,aresample,aformat,anull \
#     --enable-indev=lavfi
#   FFMPEG=<ffmpeg> make-codec-fixtures.sh <folder>
ffmpeg=${FFMPEG:-ffmpeg}
out=${1:?folder}
mkdir -p "$out"

tone() {
    rate=$1
    shift
    "$ffmpeg" -v error -y -f lavfi -i "sine=frequency=440:sample_rate=$rate:duration=2" -ac 1 -strict -2 "$@"
}

tone 48000 -c:a opus -b:a 16k -f ogg "$out/tone-opus.ogg"
tone 16000 -c:a vorbis -ac 2 -b:a 32k -f ogg "$out/tone-vorbis.ogg"
tone 16000 -c:a flac -f flac "$out/tone.flac"
tone 48000 -c:a opus -b:a 16k -f mp4 "$out/tone-opus.mp4"
tone 16000 -c:a flac -f mp4 "$out/tone-flac.mp4"

# An init and two segments for each, cut from a fragmented file at its moof boxes.
cut() {
    # cut <rate> <codec> <bitrate args or nothing> <name>
    tone "$1" -c:a "$2" $3 -f mp4 -movflags frag_every_frame+empty_moov+default_base_moof "$out/$4-frag.mp4"
    python3 - "$out/$4-frag.mp4" "$out/$4" <<'PY'
import struct, sys
data = open(sys.argv[1], 'rb').read()
boxes, at = [], 0
while at < len(data):
    size, kind = struct.unpack('>I4s', data[at:at + 8])
    boxes.append((kind, data[at:at + size]))
    at += size
init = b''.join(box for kind, box in boxes if kind in (b'ftyp', b'moov'))
rest = [box for kind, box in boxes if kind in (b'moof', b'mdat')]
pairs = [rest[i] + rest[i + 1] for i in range(0, len(rest), 2)]
half = len(pairs) // 2
open(sys.argv[2] + '-init.mp4', 'wb').write(init)
open(sys.argv[2] + '-seg-a.mp4', 'wb').write(b''.join(pairs[:half]))
open(sys.argv[2] + '-seg-b.mp4', 'wb').write(b''.join(pairs[half:]))
PY
    rm "$out/$4-frag.mp4"
}
cut 48000 opus "-b:a 16k" tone-opus-hls
cut 16000 flac "" tone-flac-hls
