// Controls for the Mac checks' stand-in for AX in ax.cpp. A voice plays at real time from when it's
// set playing, so what's built on it sees a clock like AX's.

#pragma once

#include <sndcore2/voice.h>

#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

namespace FakeAx {

// Times AX was started and quit since the process began.
unsigned starts();
unsigned quits();
// App frame callbacks registered now.
size_t frameCallbacksIn();
// The core the last start ran on.
uint32_t startCore();

// Reads every sample of every playing voice's ring the way the DSP does, so a ring freed under a
// playing voice shows up in a sanitizer run. The sum, to keep the reads.
uint64_t readPlaying();

// The core OSGetCoreId says for the calling thread from now on, 0 until set.
void setCore(uint32_t);
// The cores AXSetVoiceState, AXSetVoiceVe and AXFreeVoice were called from since the last clear.
std::set<uint32_t> voiceCallCores();
void clearVoiceCallCores();

// The voice out now that was taken index-th, oldest first, or null.
const AXVoice* voiceAt(size_t index);
// Voices AX hands out at most, 96 until set, and how many are out.
void setMostVoices(unsigned);
size_t voicesOut();
// Takes every voice out back for another app the way AX does, calling each one's callback. The
// voices stay allocated, since the caller doesn't know yet.
void takeBackAll();
// AX takes back this one voice only, which tells its callback.
void takeBack(const AXVoice*);

// What a voice was last set to.
bool playing(const AXVoice*);
uint16_t volume(const AXVoice*);
float srcRatio(const AXVoice*);
bool resampled(const AXVoice*);
int16_t volumeDelta(const AXVoice*);
uint32_t srcType(const AXVoice*);
// Left and right on the TV's and the GamePad's bus 0, and the TV's other four.
uint16_t tvVolume(const AXVoice*, unsigned side);
uint16_t drcVolume(const AXVoice*, unsigned side);
uint16_t tvChannelVolume(const AXVoice*, unsigned channel);
// The voice's mix on remote channel's speaker, and whether AXSetVoiceRmtOn has it on.
uint16_t remoteVolume(const AXVoice*, unsigned channel);
bool remoteOn(const AXVoice*);
// The AXUserBegin section the voice's last state change was in, 0 when it was in none. Sections
// count up from 1.
unsigned stateSection(const AXVoice*);

// What AVMGetTVAudioMode says, 1 until set, and whether it fails.
void setTvMode(uint32_t, bool fails = false);

// Runs count AX frames of 144 samples: every voice's volume moves by its delta a sample and keeps
// where it got to, wrapping like AX's 16 bits, then the app frame callbacks run.
void frames(unsigned count);
// The volume after each frame since the last clear, for one voice.
std::vector<uint16_t> volumes(const AXVoice*);
void clearVolumes();
uint32_t ringFrames(const AXVoice*);
bool looping(const AXVoice*);
// The frame a looping voice repeats from.
uint32_t loopOffset(const AXVoice*);

// Seconds the voice has played.
double playedSeconds(const AXVoice*);
// The next calls AXUserBegin, AXUserEnd, AXVoiceBegin or AXVoiceEnd answer -2 and change nothing,
// as AX does while it mixes a frame.
void inFrame(unsigned calls);
// The same for the next calls AXUserEnd only.
void userEndInFrame(unsigned calls);
// AXUserBegin sections open now. A voice set playing while one is open doesn't move till they've
// all ended.
int sectionsOpen();
// Voices handed out since the process began.
unsigned acquired();
// Every voice out now stops where it is, while it still counts as playing.
void stick();
// With on, every voice out now and every one handed out after stops where it is, still counting as
// playing, till it's called with off.
void stickFromNowOn(bool on);
// Voices play times faster than real time from now on, 1 to begin with.
void setSpeed(double times);

} // namespace FakeAx
