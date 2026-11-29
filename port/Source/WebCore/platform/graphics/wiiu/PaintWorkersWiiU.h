// Two paint workers that replay recorded tiles next to the engine thread, one at priority 26 on
// core 0 and one at 27 on core 2, below the player's audio, decode and trace threads and the
// engine's own. The engine thread records a pass's tiles, posts the pieces and replays what nobody
// took, then joins before the textures get used. The workers hold off while the player runs low,
// a breaker keeps them off for a while after they cost the player audio or pictures, and a tuner
// picks the engine thread alone or the workers for each size of pass by what each has cost. While
// a software decoder plays on core 2, a pass gets the core 0 worker alone.
//
// WEBKIT_PAINT_THREADS=auto (the default), 0 for the engine thread alone, or 1 or 2 for that many
// workers on every pass big enough. WEBKIT_PAINT_BREAKER=0 turns the breaker off,
// WEBKIT_PAINT_SCALED=0 keeps tiles at a contents scale other than 1 on the engine thread, and
// WEBKIT_PAINT_VERIFY=1 replays each piece again on the engine thread and paints it directly too,
// and compares both with what the pass painted.

#pragma once

#include <cstdint>
#include <string>
#include <wtf/Seconds.h>

namespace WebCore {

class PaintWorkers {
public:
    // What the workers read of the player. The player stores these and the workers load them,
    // with no read-modify-write on either side. Counts only go up while a player lives.
    struct Health {
        bool playing { false };
        bool hasAudio { false };
        bool hasVideo { false };
        uint32_t audioQueued { 0 };
        uint32_t audioLow { 0 };
        uint32_t picturesReady { 0 };
        uint32_t underruns { 0 };
        uint32_t drops { 0 };
        bool softwareVideo { false };
    };
    using HealthReader = Health (*)();
    static void setHealthReader(HealthReader);

    enum class Mode : uint8_t { Auto, Off, One, Two };
    static Mode mode();
    static void setMode(Mode);
    static bool breakerOn();
    static bool scaledTiles();
    static bool verify();
    static void setVerify(bool);
    static const char* describe();

    // Makes the threads the first time, once compositing starts. They stay for the process, parked
    // while the app is in the background.
    static void start();
    static void stop();

    // At every composite, so the breaker sees the player's counts even when nothing paints.
    static void poll();

    // Workers for a pass painting this many pixels, 0 for the engine thread alone. painted() gives
    // the pass's time back to the tuner.
    static unsigned choose(uint64_t pixels);
    static void painted(unsigned workers, uint64_t pixels, Seconds);
    // What a pass of this many pixels should take by the faster way known so far.
    static Seconds estimate(uint64_t pixels);

    using Run = void (*)(void* context, unsigned worker);
    static constexpr unsigned engine = ~0u;
    static void begin(unsigned workers);
    // False when the list is full, and the caller runs it.
    static bool post(Run, void* context);
    struct Joined {
        unsigned jobs { 0 };
        unsigned onWorkers { 0 };
        Seconds joinWait;
        unsigned heldOffMilliseconds { 0 };
    };
    static Joined join();
    // Pieces run on the workers since the process started.
    static unsigned piecesOnWorkers();

    // A threaded pass's parts, for the 10 s line.
    struct PassTimes {
        Seconds record;
        Seconds replay;
        Seconds glyphs;
        Seconds fontLockWait;
        unsigned pieces { 0 };
        // Pieces VERIFY checked, those of them that ran on a worker, and those whose pixels differ
        // from a replay of their recording or from a direct paint of the layer.
        unsigned verified { 0 };
        unsigned verifiedOnWorkers { 0 };
        unsigned mismatches { 0 };
        unsigned directMismatches { 0 };
    };
    static void addPassTimes(const PassTimes&);

    // The line since the last call, empty when nothing painted.
    static std::string takeLine();
};

} // namespace WebCore
