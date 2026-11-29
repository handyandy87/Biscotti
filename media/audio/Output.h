// The console's audio (AX) for the whole process: one owner that starts it at 48 kHz for whoever
// asks first and quits it at the process's end, and the setup that makes a voice loop over a ring
// of 16-bit samples to the TV and the GamePad with a mix row of its own, resampled by the voice
// itself. It hands no voices out, so an app that plays one stream can take its own with
// AXAcquireVoice and never build Voices.h.
//
// Internal.

#pragma once

#include "Layout.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

struct AXVoice;

namespace Media::Audio {

class Output {
public:
    // AX's own rate. Voices at any other rate go through their SRC.
    static constexpr uint32_t kRate = 48000;

    // The core AX starts on when AUDIO_AX_CORE is value: 0, 1 or 2, "caller" or -1 for the starting
    // thread's own core (answered as -1), and 2 for nothing set or anything else. note says what was
    // wrong with a value that was ignored, nullptr when nothing was.
    struct AxCore {
        int core { 2 };
        const char* note { nullptr };
    };
    static AxCore axCoreFor(const char* value)
    {
        AxCore result;
        if (!value || !*value)
            return result;
        if (!strcmp(value, "caller") || !strcmp(value, "-1")) {
            result.core = -1;
            return result;
        }
        if (value[1] == 0 && value[0] >= '0' && value[0] <= '2') {
            result.core = value[0] - '0';
            return result;
        }
        result.note = "isn't 0, 1, 2 or caller, so 2";
        return result;
    }

    // Starts AX unless it's up already, from a thread on the core AUDIO_AX_CORE names (2 when unset),
    // or from the calling thread's own core with AUDIO_AX_CORE=caller, which then counts as AX's.
    // who goes in the log line. Returns the core it started AX on, or -1 when it was up already.
    // Safe from any thread. Unless AUDIO_FRAME_WATCH=0 a frame callback stamps every AX frame from
    // then on. With AUDIO_HOLD_TRACE set it starts HoldTrace.h's trace on that core.
    static int start(const char* who);
    // A line when AX frames came late since the last one, 5 s apart at most. For an app's main loop.
    static void logFrames();
    // The clock the frame watch stamps frames with, in microseconds, wrapping at 32 bits.
    static uint32_t micros();
    // The late AX frame gaps, over 2 frame times, that overlap from to to on micros()'s clock, out of
    // the last 32: how many and the longest. Nothing without the frame watch.
    struct FrameGaps {
        uint32_t count { 0 };
        uint32_t worstMicros { 0 };
    };
    static FrameGaps frameGaps(uint32_t from, uint32_t to);
    // How many AX frames the frame watch has stamped since AX started, 0 without the watch.
    static uint32_t axFrames();
    // Quits AX if start() started it. Only at the process's end, once every voice has gone back.
    static void stop();
    // Whether AX is up, whoever started it.
    static bool up();

    // The TV audio setting now, TvStereo when AVM doesn't say.
    static uint32_t tvMode();
    // The SRC type a voice off AX's rate gets when AUDIO_SRC_TYPE is value: 1 to 4 as given, and
    // otherwise 4 (AX_VOICE_SRC_TYPE_UNK2, the 16 kHz tap filter) for a looping voice, which is how
    // streams play, and 1 (AX_VOICE_SRC_TYPE_LINEAR) for a sound played once.
    static uint32_t srcTypeFor(const char* value, bool looping);
    // The same with AUDIO_SRC_TYPE from the environment.
    static uint32_t srcType(bool looping);
    // AUDIO_TV_ORDER from the environment, through tvOrderFor().
    static TvOrder tvOrder();

    // Sets up voice, between AXVoiceBegin and AXVoiceEnd, to loop over frames samples at ring (the
    // start of a 64-byte aligned block, flushed) and play them at sampleRate into the TV and the
    // GamePad with row, at full volume on the voice. It plays from the start once, then repeats from
    // frame loopFrom to the end, or to frame loopTo when that's less than frames.
    static void loop(AXVoice*, int16_t* ring, uint32_t frames, uint32_t sampleRate, const Row&, uint32_t loopFrom = 0, uint32_t loopTo = UINT32_MAX);
    // The same, to play frames samples at data once. The voice stops itself after the last one.
    static void once(AXVoice*, int16_t* data, uint32_t frames, uint32_t sampleRate, const Row&);
    // Sets only the voice's TV and GamePad mix to row, between AXVoiceBegin and AXVoiceEnd, which
    // takes effect at the next AX frame without touching where the voice is.
    static void mix(AXVoice*, const Row&);
};

} // namespace Media::Audio
