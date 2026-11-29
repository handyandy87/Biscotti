#!/usr/bin/env python3
"""Makes the level clips under OUTDIR, each as AC-3 5.1 and as AAC stereo, with an FFmpeg that has
the ac3 and aac encoders (FFMPEG, default ffmpeg) and numpy.
    make-level-clips.py OUTDIR
pink: independent pink noise at -20 dBFS RMS in every channel, the LFE's below 120 Hz. The stereo
    clip has the same in its two.
speech: a voice-like tone mix (a 140 Hz harmonic series in syllables) at -20 dBFS RMS in the
    center over -50 dBFS room tone. The stereo clip has the voice at -23 in both sides, the same
    loudness as one center channel at -20.
film: dialog at -27 in the center, music at -24 in the fronts, ambience at -30 in the surrounds,
    and three hits in every channel that peak near full scale, with rumble in the LFE. The AC-3
    clip says dialnorm -27. The stereo clip is the ITU fold of the same channels (center and
    surrounds at -3 dB, LFE out) through a soft clip.
Each clip is 2.5 s at 48 kHz. Random bytes in a bitstream can read as a pictograph to the style scan,
so a clip whose bytes do is encoded again, 0.01 dB quieter with dither at -80 dBFS from another seed.
"""
import os
import struct
import subprocess
import sys

import numpy as np

ffmpeg = os.environ.get("FFMPEG", "ffmpeg")
rate = 48000
seconds = 2.5
count = int(rate * seconds)
# FL FR FC LFE SL SR, AC-3's 3/2+LFE.
five_one_mask = 0x60F
stereo_mask = 0x3


def db(value):
    return 10 ** (value / 20)


def rms(signal):
    return float(np.sqrt(np.mean(signal ** 2)))


def at_level(signal, level):
    return signal * (db(level) / rms(signal))


def pink(seed):
    # White noise shaped by 1/sqrt(f) in the frequency domain.
    generator = np.random.default_rng(seed)
    spectrum = np.fft.rfft(generator.standard_normal(count))
    frequencies = np.fft.rfftfreq(count, 1 / rate)
    frequencies[0] = frequencies[1]
    signal = np.fft.irfft(spectrum / np.sqrt(frequencies), count)
    return signal


def low_pass(signal, corner):
    spectrum = np.fft.rfft(signal)
    frequencies = np.fft.rfftfreq(len(signal), 1 / rate)
    spectrum[frequencies > corner] = 0
    return np.fft.irfft(spectrum, len(signal))


def voice(seed):
    generator = np.random.default_rng(seed)
    t = np.arange(count) / rate
    pitch = 140 * (1 + 0.04 * np.sin(2 * np.pi * 0.7 * t))
    phase = 2 * np.pi * np.cumsum(pitch) / rate
    signal = np.zeros(count)
    for harmonic in range(1, 25):
        # Two formant bumps over a falling slope.
        frequency = 140 * harmonic
        weight = (1 / harmonic) * (1 + 2 * np.exp(-((frequency - 600) / 250) ** 2) + 1.5 * np.exp(-((frequency - 1800) / 400) ** 2))
        signal += weight * np.sin(harmonic * phase + generator.uniform(0, 2 * np.pi))
    # Syllables about four a second with short gaps.
    envelope = np.clip(np.sin(2 * np.pi * 3.7 * t + 0.3 * np.sin(2 * np.pi * 0.9 * t)), 0, None) ** 0.6
    return signal * envelope


def hits():
    signal = np.zeros(count)
    for start in (0.4, 1.1, 1.8):
        at = int(start * rate)
        length = int(0.5 * rate)
        t = np.arange(length) / rate
        burst = np.random.default_rng(int(start * 10)).standard_normal(length) * np.exp(-t * 9)
        signal[at:at + length] += burst
    return signal / np.max(np.abs(signal))


def write_wav(path, channels, mask):
    frames = np.stack(channels, axis=1).astype("<f4")
    data = frames.tobytes()
    count_channels = len(channels)
    # WAVE_FORMAT_EXTENSIBLE with float samples, so the channel mask travels with the file.
    fmt = struct.pack("<HHIIHHHHI16s", 0xFFFE, count_channels, rate, rate * 4 * count_channels, 4 * count_channels, 32, 22, 32,
                      mask, bytes.fromhex("0300000000001000800000aa00389b71"))
    with open(path, "wb") as out:
        out.write(b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt) + 8 + len(data)) + b"WAVE")
        out.write(b"fmt " + struct.pack("<I", len(fmt)) + fmt)
        out.write(b"data" + struct.pack("<I", len(data)) + data)


def encode(wav, out, codec_args):
    subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", wav] + codec_args + ["-map_metadata", "-1",
                   "-fflags", "+bitexact", "-flags:a", "+bitexact", out], check=True)


# Unicode Extended_Pictographic, less the legacy text symbols.
pictographs = """231A-231B 2328 2388 23CF 23E9-23F3 23F8-23FA 2600-2605 2607-2612 2614-2685 2690-2705 2708-2712 2714 2716
    271D 2721 2728 2733-2734 2744 2747 274C 274E 2753-2755 2757 2763-2767 2795-2797 27A1 27B0 27BF 2934-2935 2B05-2B07
    2B1B-2B1C 2B50 2B55 1F000-1F0FF 1F10D-1F10F 1F12F 1F16C-1F171 1F17E-1F17F 1F18E 1F191-1F19A 1F1AD-1F1E5 1F201-1F20F
    1F21A 1F22F 1F232-1F23A 1F23C-1F23F 1F249-1F3FA 1F400-1F53D 1F546-1F64F 1F680-1F6FF 1F774-1F77F 1F7D5-1F7FF
    1F80C-1F80F 1F848-1F84F 1F85A-1F85F 1F888-1F88F 1F8AE-1F8FF 1F90C-1F93A 1F93C-1F945 1F947-1FAFF 1FC00-1FFFD"""
spans = [(int(a, 16), int(b or a, 16)) for a, _, b in (token.partition("-") for token in pictographs.split())]


def readable(path):
    text = open(path, "rb").read().decode("utf-8", "replace")
    return not any(a <= ord(c) <= b for c in text for a, b in spans if ord(c) >= 0x2300)


def encode_clean(channels, mask, wav, out, codec_args):
    for attempt in range(100):
        dither = [np.random.default_rng(1000 + attempt * 8 + index).standard_normal(count) * db(-80) if attempt else 0
                  for index in range(len(channels))]
        nudge = db(-0.01 * attempt)
        write_wav(wav, [channel * nudge + noise for channel, noise in zip(channels, dither)], mask)
        encode(wav, out, codec_args)
        if readable(out):
            os.remove(wav)
            return
    raise SystemExit("%s: no clean encode in 100 tries" % out)


def make(directory, name, five_one, stereo, dialnorm=-31):
    encode_clean(five_one, five_one_mask, os.path.join(directory, name + "-51.wav"), os.path.join(directory, "level-%s.ac3" % name),
                 ["-c:a", "ac3", "-b:a", "256k", "-dialnorm", str(dialnorm)])
    encode_clean(stereo, stereo_mask, os.path.join(directory, name + "-20.wav"), os.path.join(directory, "level-%s.m4a" % name),
                 ["-c:a", "aac", "-b:a", "128k"])


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 1
    directory = sys.argv[1]
    os.makedirs(directory, exist_ok=True)

    noise = [at_level(pink(seed), -20) for seed in range(6)]
    noise[3] = at_level(low_pass(pink(3), 120), -20)
    make(directory, "pink", noise, [at_level(pink(10), -20), at_level(pink(11), -20)])

    room = [at_level(pink(20 + seed), -50) for seed in range(6)]
    speech = at_level(voice(1), -20)
    five = list(room)
    five[2] = speech + room[2]
    five[3] = np.zeros(count)
    stereo_voice = at_level(voice(1), -23)
    make(directory, "speech", five, [stereo_voice + room[0], stereo_voice + room[1]])

    burst = hits()
    music_left = at_level(pink(30), -24)
    music_right = at_level(pink(31), -24)
    film = [
        music_left + 0.85 * burst,
        music_right + 0.85 * np.roll(burst, 7),
        at_level(voice(2), -27) + 0.6 * burst,
        at_level(low_pass(np.random.default_rng(40).standard_normal(count), 80), -26) + 0.5 * low_pass(burst, 100),
        at_level(pink(32), -30) + 0.7 * np.roll(burst, 13),
        at_level(pink(33), -30) + 0.7 * np.roll(burst, 21),
    ]
    film = [np.clip(channel, -0.97, 0.97) for channel in film]
    left = film[0] + db(-3) * film[2] + db(-3) * film[4]
    right = film[1] + db(-3) * film[2] + db(-3) * film[5]
    make(directory, "film", film, [np.tanh(left), np.tanh(right)], dialnorm=-27)
    return 0


if __name__ == "__main__":
    sys.exit(main())
