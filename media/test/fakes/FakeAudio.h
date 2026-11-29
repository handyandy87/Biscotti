// Controls for the Mac checks' stand-in for AX.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace FakeAudio {

// Every voice open now stops where it is, while it still counts as playing.
void stick();
// Every voice plays times faster than real time from now on, 1 to begin with.
void setSpeed(double times);

// Ways the next read of every open voice's position can go wrong, once.
enum class Glitch { None, OffsetPastEnd, LapsJump };
void glitch(Glitch);
// Position reads any output has left out since the process began.
unsigned ignoredReads();
// From now on the frames written to any voice are kept, interleaved, for written().
void keep();
std::vector<int16_t> written();
// Where in written() a voice ran out of what was written to it, each time since keep(), in frames.
// What AX plays then isn't kept.
std::vector<size_t> underruns();
// What the last setVolume() on any output set, 1 before one.
float volume();

} // namespace FakeAudio
