// The browser's sound archive (BFSAR) turned into one mono 16-bit clip per sound event, at load.
// Plain C++, so the Mac tests run it.
//
// A wave sound plays its wave once at its pitch. A sequence sound runs its sequence once (loops and
// backward jumps end a track) and mixes each note's bank wave in at its tick, key and velocity.
// Waves are PCM8, PCM16 or DSP-ADPCM, mixed down to mono, resampled linearly to the first note's
// rate, scaled by the sound's volume and cut at the last sample above 2. A note the sequence holds
// longer than its wave plays, on a wave with a repeat section, repeats that section until the hold ends and
// fades out over the last 30 ms; any other note plays its wave once. Notes a track ties together
// are one voice: the first note's attack, then the wave's loop for as long as the chain is held, with
// each note setting the volume over 3 ms. A tied voice that runs to the sequence's own backward
// jump ends a multiple of the wave loop after the jump's tick, so the sound repeats with no step.
// A sequence that hits a command it can't follow keeps its first note. Every read is checked against the
// archive, and counts, lengths and steps all have caps, so a broken archive fails one sound and not the app.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Present {

constexpr size_t kMaxSoundArchive = 8u << 20;
// About 43 s at 48 kHz, far past any UI sound.
constexpr size_t kMaxSoundFrames = 1u << 21;

struct RenderedSound {
    std::string name;
    uint32_t rate { 0 };
    std::vector<int16_t> samples;
};

// Renders each of names, in that order, into sounds. A name the archive doesn't have, or can't
// render, goes into skipped as "NAME: why". False with a reason when the archive itself is broken.
bool renderSounds(const uint8_t* data, size_t size, const std::vector<std::string>& names, std::vector<RenderedSound>& sounds,
    std::vector<std::string>& skipped, std::string& reason);

// Every sound event's name in the archive, in its order. False with a reason when it's broken.
bool soundNames(const uint8_t* data, size_t size, std::vector<std::string>& names, std::string& reason);

} // namespace Present
