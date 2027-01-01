// The one owner of the console's H.264 decoder. decode.c is a single decoder over one block of
// memory, so every player that wants it takes a lease here, one at a time: it sets up at its own
// size, decodes, and gives the lease back. The owner holds the block for the app's life and hears
// ProcUI's release and acquire, since H264DEC can only be called while the app has the foreground.
//
// Calls into H264DEC run outside the owner's lock and past decode.c's call hook, which turns them
// down once a release has begun. The release waits a bounded time and never calls H264DEC itself.

#pragma once

#include "DecodeStats.h"
#include "DecoderFit.h"
#include "H264.h"
#include "moonlight/decode.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace Media {

class HardwareH264 {
public:
    // What the block is set aside for, kHardwareDecoderBlock. A picture of another shape fits
    // when it has no more bytes than a 1080p one, so 720x1280 does and 1080x1920 doesn't.
    static constexpr DecoderBlock kBlock = kHardwareDecoderBlock;
    static constexpr int kLargestWidth = kBlock.width;
    static constexpr int kLargestHeight = kBlock.height;
    static constexpr int kTextures = kBlock.textures;
    static constexpr size_t kMaxUnit = kBlock.maxUnit;
    // Empty when a setup for width by height pictures with textures of them and units of maxUnit
    // fits the block, else what's over. Pure, for a ladder to leave such pictures out up front.
    static std::string fitOver(uint32_t width, uint32_t height, int textures = kTextures, size_t maxUnit = kMaxUnit)
    {
        return decoderFitOver(width, height, textures, maxUnit, kBlock);
    }

    // Whoever holds the lease. The calls come on ProcUI's thread and must not give the lease back.
    class Holder {
    public:
        virtual ~Holder() = default;
        // The app is giving up the foreground: clean up the lease on the decoding thread. Returns
        // at once. The release waits up to 2 s in all for the cleanup, and setup is refused until
        // the foreground comes back.
        virtual void stopDecoding() = 0;
        // The app has the foreground again, so setup works again. Decoding restarts at a keyframe.
        virtual void setUpAgain() = 0;
        // What the decoding thread and the others are doing, for a release that stopped waiting.
        virtual std::string decodeState() { return { }; }
    };

    // The decoder while a holder has it. The calls are decode.h's, and every call past setup
    // comes from one thread at a time. Destroying the lease gives it back, cleaning up first if
    // it's still set up, so nothing may call it by then.
    class Lease {
    public:
        ~Lease();
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;

        // For pictures of width by height with buffers textures, within the block. Ends the last
        // setup first. Returns 0, or -1 without the foreground or past the block.
        int setup(int width, int height, int buffers, size_t maxUnit);
        // Ends the decoder, or leaves that for the acquire when the foreground has gone.
        void cleanup();
        bool setUp() const;

        yuv_texture_t* texture(int index) { return wiiu_decoder_texture(index); }
        // decode.h's, or WIIU_DECODER_NOT_NOW once a release has begun or after one that gave up
        // with the decoder set up, when the next picture takes a new setup. Both count toward
        // DecodeStats' line, which goes to the system log every 5 s while units go in.
        int decode(const uint8_t* unit, size_t length, int index, double timestamp);
        int takeOutput(int* index, double* timestamp);
        // Does nothing once a release has begun.
        void flush();
        void keepAllNals(bool keep) { wiiu_decoder_keep_all_nals(keep ? 1 : 0); }

    private:
        friend class HardwareH264;
        explicit Lease(HardwareH264& owner)
            : m_owner(owner)
        {
        }

        HardwareH264& m_owner;
        DecodeStats m_stats;
    };

    // The owner, made on the first call, which sets the block aside and registers the ProcUI
    // callbacks. Call it early, while the heap is still in one piece.
    static HardwareH264& shared();

    // The lease, for holder. When someone else has it this waits up to wait for it to come back,
    // and returns nullptr if it doesn't, or as soon as giveUp says true, which it asks every 10 ms
    // without the owner's lock. A lease taken without the foreground can't set up until holder
    // hears setUpAgain().
    std::unique_ptr<Lease> take(Holder& holder, std::chrono::milliseconds wait = std::chrono::milliseconds(0),
        const std::function<bool()>& giveUp = nullptr);

    // Takes no lock, so it never waits on a setup or cleanup.
    bool foreground() const;
    // Whether the block got set aside. Without it the first setup sets aside just what it asks for,
    // and that goes again when the lease comes back.
    bool reserved() const { return m_reserved; }
    // The call into H264DEC running now and for how long, or "no call", and whether there is one.
    // Neither takes a lock.
    std::string callState() const;
    bool inCall() const;
    // The same, with when the call began on DecodePhase's clock. False with no call. Takes no lock.
    bool callRunning(uint32_t& started) const;

    // ProcUI's release and acquire, at priority 110. The Mac checks call them directly.
    void foregroundReleased();
    void foregroundAcquired();
    // How long the release waits for the decoder, 2 s unless the Mac checks set it.
    void setReleaseWait(std::chrono::milliseconds);
    // For the Mac checks: called without m_lock as each setup begins, with false, and when one is
    // refused because the foreground is down, with true. Null for none, and set only while no
    // setup runs.
    void setSetupHook(std::function<void(bool refused)>);

    // Something else that follows the foreground on these same callbacks, such as the Router's
    // audio, so nothing registers with ProcUI twice. It hears a release before the holder and an
    // acquire after it, on ProcUI's thread, and must not take or give back a lease. Each owner has
    // one, and null takes that owner's off. Once this returns, the one before it isn't called again.
    void setForegroundListener(const void* owner, std::function<void(bool foreground)>);

    HardwareH264(const HardwareH264&) = delete;
    HardwareH264& operator=(const HardwareH264&) = delete;

private:
    HardwareH264();
    ~HardwareH264();

    static int callHook(int call);

    void giveBack();
    // All with m_lock held. end lets it go while H264DEC ends. enter and leave go around each call
    // that can reach H264DEC, with m_busy set and m_lock let go between them.
    void end(std::unique_lock<std::mutex>&);
    void waitIdle(std::unique_lock<std::mutex>&);
    void enter(std::unique_lock<std::mutex>&);
    void leave(std::unique_lock<std::mutex>&);

    // Held while a holder hears a release or acquire and while the lease goes back, so a holder
    // is never called once its lease is gone. Taken before m_lock, never after.
    std::mutex m_callLock;
    void tellListeners(bool foreground);

    // Held while the listeners are called and while they change.
    std::mutex m_listenerLock;
    std::vector<std::pair<const void*, std::function<void(bool)>>> m_listeners;
    mutable std::mutex m_lock;
    std::condition_variable m_changed;
    Holder* m_holder = nullptr;
    // decode.c has a decoder not yet ended, and a call is in it outside m_lock.
    bool m_setUp = false;
    bool m_busy = false;
    // A release stopped waiting, so nothing decodes until the next setup, and how many have, so a
    // setup can tell one came while it ran.
    bool m_needsSetup = false;
    unsigned m_giveUps = 0;
    bool m_reserved = false;
    std::atomic<int> m_releaseWait { 2000 };
    std::function<void(bool)> m_setupHook;
    // Read anywhere, the call hook included, and written by the release, the acquire and the hook.
    // Plain loads and stores on a 32-byte block of its own, Espresso's cache line, so no other data
    // shares the line between cores.
    struct alignas(32) Flags {
        // No release has begun, so calls that decode can start, and the release is still waiting,
        // so calls that end the decoder can.
        std::atomic<bool> foreground { true };
        std::atomic<bool> reachable { true };
        std::atomic<int> call { WIIU_DECODER_CALL_NONE };
        std::atomic<uint32_t> callStarted { 0 };
    };
    Flags m_flags;
};

} // namespace Media
