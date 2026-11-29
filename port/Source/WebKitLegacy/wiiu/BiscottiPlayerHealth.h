/*
 * The player's numbers the engine's paint workers watch, on their own so the media layer stores them
 * without the rest of BiscottiInternal.h. BiscottiInternal.h includes it.
 *
 * Each declaration's comment starts with how settled it is, as in Biscotti.h.
 */

#pragma once

#include <atomic>
#include <cstdint>

namespace Biscotti {

// Internal.
// What the engine's paint workers watch of the players, which each one's audio thread stores and the
// workers load, each field on its own; the two counts go up by atomic adds. playing is 0 with
// nothing playing, the audio fields are frames, picturesReady the pictures decoded ahead,
// softwareVideo 1 while a software decoder has the video, and the two counts only go up.
struct alignas(64) PlayerHealth {
    std::atomic<uint32_t> playing { 0 };
    std::atomic<uint32_t> hasAudio { 0 };
    std::atomic<uint32_t> hasVideo { 0 };
    std::atomic<uint32_t> audioQueued { 0 };
    std::atomic<uint32_t> audioLow { 0 };
    std::atomic<uint32_t> picturesReady { 0 };
    std::atomic<uint32_t> underruns { 0 };
    std::atomic<uint32_t> drops { 0 };
    std::atomic<uint32_t> softwareVideo { 0 };
};
// Internal.
inline PlayerHealth playerHealth;

} // namespace Biscotti
