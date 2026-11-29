#!/usr/bin/env python3
"""Makes the output clips under OUTDIR with an FFmpeg that has the ac3 and aac encoders (FFMPEG,
default ffmpeg) and numpy.
    make-output-clips.py OUTDIR
channels-51.m4a: AC-3 5.1. Each channel plays alone in stream order, FL FR FC LFE SL SR, for 2 s,
    as that many beeps: one for FL up to six for SR. The beeps are 1 kHz at -12 dBFS, 150 ms on and
    150 ms off, and the LFE's are 50 Hz, 300 ms on. 12 s at 48 kHz.
sweep-44k.m4a: AAC stereo at 44.1 kHz, a log sine sweep from 20 Hz to 20 kHz over 10 s at -12 dBFS
    in both channels, for hearing the voice's resampler.
Random bytes in a bitstream can read as a pictograph to the style scan, so a clip whose bytes do is
encoded again 0.01 dB quieter with dither at -80 dBFS from another seed.
"""
import os
import struct
import subprocess
import sys

import numpy as np

ffmpeg = os.environ.get("FFMPEG", "ffmpeg")
rate = 48000
slot = 2.0
count = int(rate * slot * 6)
# FL FR FC LFE SL SR, AC-3's 3/2+LFE.
five_one_mask = 0x60F


def db(value):
    return 10 ** (value / 20)


def beeps(index):
    lfe = index == 3
    frequency, on, off = (50.0, 0.3, 0.15) if lfe else (1000.0, 0.15, 0.15)
    signal = np.zeros(count)
    ramp = int(rate * 0.005)
    length = int(rate * on)
    envelope = np.ones(length)
    envelope[:ramp] = np.linspace(0, 1, ramp)
    envelope[-ramp:] = np.linspace(1, 0, ramp)
    tone = np.sin(2 * np.pi * frequency * np.arange(length) / rate) * envelope * db(-12)
    start = int(rate * slot * index)
    for beep in range(index + 1):
        at = start + int(rate * (on + off) * beep)
        signal[at:at + length] = tone
    return signal


def sweep():
    sweep_rate = 44100
    seconds = 10.0
    t = np.arange(int(sweep_rate * seconds)) / sweep_rate
    low, high = 20.0, 20000.0
    span = np.log(high / low)
    signal = np.sin(2 * np.pi * low * seconds / span * (np.exp(t / seconds * span) - 1)) * db(-12)
    ramp = int(sweep_rate * 0.01)
    signal[:ramp] *= np.linspace(0, 1, ramp)
    signal[-ramp:] *= np.linspace(1, 0, ramp)
    return [signal, signal]


def write_wav(path, channels, mask, wav_rate):
    frames = np.stack(channels, axis=1).astype("<f4")
    data = frames.tobytes()
    # WAVE_FORMAT_EXTENSIBLE with float samples, so the channel mask travels with the file.
    fmt = struct.pack("<HHIIHHHHI16s", 0xFFFE, len(channels), wav_rate, wav_rate * 4 * len(channels), 4 * len(channels), 32, 22,
                      32, mask, bytes.fromhex("0300000000001000800000aa00389b71"))
    with open(path, "wb") as out:
        out.write(b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt) + 8 + len(data)) + b"WAVE")
        out.write(b"fmt " + struct.pack("<I", len(fmt)) + fmt)
        out.write(b"data" + struct.pack("<I", len(data)) + data)


# Unicode Extended_Pictographic, less the legacy text symbols, and the dashes the scan refuses.
pictographs = """2013-2014 231A-231B 2328 2388 23CF 23E9-23F3 23F8-23FA 2600-2605 2607-2612 2614-2685 2690-2705 2708-2712 2714
    2716 271D 2721 2728 2733-2734 2744 2747 274C 274E 2753-2755 2757 2763-2767 2795-2797 27A1 27B0 27BF 2934-2935
    2B05-2B07 2B1B-2B1C 2B50 2B55 1F000-1F0FF 1F10D-1F10F 1F12F 1F16C-1F171 1F17E-1F17F 1F18E 1F191-1F19A 1F1AD-1F1E5
    1F201-1F20F 1F21A 1F22F 1F232-1F23A 1F23C-1F23F 1F249-1F3FA 1F400-1F53D 1F546-1F64F 1F680-1F6FF 1F774-1F77F
    1F7D5-1F7FF 1F80C-1F80F 1F848-1F84F 1F85A-1F85F 1F888-1F88F 1F8AE-1F8FF 1F90C-1F93A 1F93C-1F945 1F947-1FAFF
    1FC00-1FFFD"""
spans = [(int(a, 16), int(b or a, 16)) for a, _, b in (token.partition("-") for token in pictographs.split())]


def readable(path):
    text = open(path, "rb").read().decode("utf-8", "replace")
    return not any(a <= ord(c) <= b for c in text if ord(c) >= 0x2013 for a, b in spans)


def encode_clean(channels, mask, wav_rate, out, codec_args):
    wav = out + ".wav"
    for attempt in range(100):
        nudge = db(-0.01 * attempt)
        dither = [np.random.default_rng(2000 + attempt * 8 + index).standard_normal(len(channels[0])) * db(-80) if attempt else 0
                  for index in range(len(channels))]
        write_wav(wav, [channel * nudge + noise for channel, noise in zip(channels, dither)], mask, wav_rate)
        subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", wav] + codec_args
                       + ["-map_metadata", "-1", "-fflags", "+bitexact", "-flags:a", "+bitexact", out], check=True)
        if readable(out):
            os.remove(wav)
            return
    os.remove(wav)
    raise SystemExit("%s: no clean encode in 100 tries" % out)


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 1
    directory = sys.argv[1]
    encode_clean([beeps(index) for index in range(6)], five_one_mask, rate, os.path.join(directory, "channels-51.m4a"),
                 ["-c:a", "ac3", "-b:a", "192k"])
    encode_clean(sweep(), 0x3, 44100, os.path.join(directory, "sweep-44k.m4a"), ["-c:a", "aac", "-b:a", "128k"])
    return 0


if __name__ == "__main__":
    sys.exit(main())
