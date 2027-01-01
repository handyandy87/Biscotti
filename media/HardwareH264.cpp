#include "HardwareH264.h"

#include "DecodePhase.h"

#include <coreinit/debug.h>
#include <coreinit/time.h>

#include <algorithm>
#include <cstdio>
#ifdef __WIIU__
#include <proc_ui/procui.h>
#endif

namespace Media {

namespace {

// How often a take() that waits asks its caller whether to give up.
constexpr auto kGiveUpPoll = std::chrono::milliseconds(10);
// How long a release gives the holder's thread to end an idle decoder before it ends it itself.
constexpr auto kEndGrace = std::chrono::milliseconds(150);

// The owner the call hook reads, set once it's made.
HardwareH264* s_owner;

const char* callName(int call)
{
    switch (call) {
    case WIIU_DECODER_CALL_SETUP:
        return "in setup";
    case WIIU_DECODER_CALL_SET_BITSTREAM:
        return "in SetBitstream";
    case WIIU_DECODER_CALL_EXECUTE:
        return "in Execute";
    case WIIU_DECODER_CALL_FLUSH:
        return "in Flush";
    case WIIU_DECODER_CALL_END:
        return "in End";
    case WIIU_DECODER_CALL_CLOSE:
        return "in Close";
    default:
        return "no call";
    }
}

#ifdef __WIIU__
uint32_t released(void*)
{
    HardwareH264::shared().foregroundReleased();
    return 0;
}

uint32_t acquired(void*)
{
    HardwareH264::shared().foregroundAcquired();
    return 0;
}
#endif

} // namespace

HardwareH264& HardwareH264::shared()
{
    static HardwareH264 owner;
    return owner;
}

HardwareH264::HardwareH264()
{
    m_reserved = !wiiu_decoder_reserve(kLargestWidth, kLargestHeight, kTextures, kMaxUnit);
    if (!m_reserved)
        OSReport("HardwareH264: no memory set aside for the video decoder\n");
    s_owner = this;
    wiiu_decoder_set_call_hook(callHook);
#ifdef __WIIU__
    // ProcUI can't give a callback back, so they stay for the process, like the owner.
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, released, nullptr, 110);
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, acquired, nullptr, 110);
#endif
}

HardwareH264::~HardwareH264()
{
    std::unique_lock<std::mutex> locker(m_lock);
    // Without the foreground the decoder can't be ended, and the process is going anyway.
    if (m_busy || (m_setUp && !m_flags.reachable.load()))
        return;
    end(locker);
    wiiu_decoder_release();
}

// Runs on the thread about to call into H264DEC, so it only reads and writes m_flags.
int HardwareH264::callHook(int call)
{
    Flags& flags = s_owner->m_flags;
    if (call == WIIU_DECODER_CALL_NONE) {
        flags.call.store(WIIU_DECODER_CALL_NONE);
        return 1;
    }
    bool ending = call == WIIU_DECODER_CALL_END || call == WIIU_DECODER_CALL_CLOSE;
    if (!(ending ? flags.reachable.load() : flags.foreground.load()))
        return 0;
    flags.callStarted.store(DecodePhase::milliseconds());
    flags.call.store(call);
    return 1;
}

std::unique_ptr<HardwareH264::Lease> HardwareH264::take(Holder& holder, std::chrono::milliseconds wait,
    const std::function<bool()>& giveUp)
{
    auto deadline = std::chrono::steady_clock::now() + wait;
    std::unique_lock<std::mutex> locker(m_lock);
    while (m_holder) {
        // Asked without m_lock, since giveUp takes the holder's own lock.
        if (giveUp) {
            locker.unlock();
            bool stop = giveUp();
            locker.lock();
            if (stop)
                return nullptr;
            if (!m_holder)
                break;
        }
        auto now = std::chrono::steady_clock::now();
        if (now >= deadline)
            return nullptr;
        m_changed.wait_until(locker, giveUp ? std::min(deadline, now + kGiveUpPoll) : deadline);
    }
    m_holder = &holder;
    return std::unique_ptr<Lease>(new Lease(*this));
}

void HardwareH264::giveBack()
{
    // Ended before m_callLock, which a release holds while it waits for this same end.
    {
        std::unique_lock<std::mutex> locker(m_lock);
        end(locker);
    }
    std::lock_guard<std::mutex> calls(m_callLock);
    std::unique_lock<std::mutex> locker(m_lock);
    // A decoder a release left set up keeps its memory until the acquire ends it.
    if (!m_reserved && !m_setUp)
        wiiu_decoder_release();
    m_holder = nullptr;
    m_changed.notify_all();
}

void HardwareH264::waitIdle(std::unique_lock<std::mutex>& locker)
{
    m_changed.wait(locker, [this] { return !m_busy; });
}

void HardwareH264::enter(std::unique_lock<std::mutex>& locker)
{
    m_busy = true;
    locker.unlock();
}

void HardwareH264::leave(std::unique_lock<std::mutex>& locker)
{
    bool active = wiiu_decoder_active();
    locker.lock();
    m_busy = false;
    m_setUp = active;
    m_changed.notify_all();
}

void HardwareH264::end(std::unique_lock<std::mutex>& locker)
{
    waitIdle(locker);
    if (!m_setUp)
        return;
    // Past a release that gave up, the call hook turns End and Close down, so the decoder stays
    // set up for the acquire to end. After the acquire, one that crossed the release until a new
    // setup ends without a flush.
    bool crossed = m_needsSetup;
    enter(locker);
    if (crossed)
        wiiu_decoder_end();
    else
        wiiu_decoder_cleanup();
    leave(locker);
}

bool HardwareH264::foreground() const
{
    return m_flags.foreground.load();
}

std::string HardwareH264::callState() const
{
    int call = m_flags.call.load();
    if (call == WIIU_DECODER_CALL_NONE)
        return callName(call);
    char text[48];
    snprintf(text, sizeof(text), "%s for %u ms", callName(call),
        static_cast<unsigned>(DecodePhase::milliseconds() - m_flags.callStarted.load()));
    return text;
}

bool HardwareH264::inCall() const
{
    return m_flags.call.load() != WIIU_DECODER_CALL_NONE;
}

bool HardwareH264::callRunning(uint32_t& started) const
{
    // The call and its start are set apart, so a read that crossed two calls is thrown away.
    int call = m_flags.call.load();
    started = m_flags.callStarted.load();
    return call != WIIU_DECODER_CALL_NONE && m_flags.call.load() == call && m_flags.callStarted.load() == started;
}

void HardwareH264::setReleaseWait(std::chrono::milliseconds wait)
{
    m_releaseWait = static_cast<int>(wait.count());
}

void HardwareH264::setSetupHook(std::function<void(bool)> hook)
{
    m_setupHook = std::move(hook);
}

void HardwareH264::setForegroundListener(const void* owner, std::function<void(bool)> listener)
{
    std::lock_guard<std::mutex> locker(m_listenerLock);
    for (auto at = m_listeners.begin(); at != m_listeners.end(); ++at) {
        if (at->first == owner) {
            m_listeners.erase(at);
            break;
        }
    }
    if (listener)
        m_listeners.emplace_back(owner, std::move(listener));
}

void HardwareH264::tellListeners(bool foreground)
{
    std::lock_guard<std::mutex> locker(m_listenerLock);
    for (auto& listener : m_listeners)
        listener.second(foreground);
}

void HardwareH264::foregroundReleased()
{
    // First, before any lock, so no call that decodes or sets up starts from here on. A call that
    // read the flag just before still runs, which the wait below covers.
    m_flags.foreground.store(false);
    uint32_t started = DecodePhase::milliseconds();
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(m_releaseWait.load());
    tellListeners(false);
    std::lock_guard<std::mutex> calls(m_callLock);
    Holder* holder;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        holder = m_holder;
    }
    if (holder)
        holder->stopDecoding();
    // One wait in all for the call running to come back and the holder's cleanup to end the
    // decoder, which with the flag down skips the flush. Past it the foreground goes with the
    // decoder as it is: waiting on ProcUI's thread for a call that doesn't come back holds up
    // HOME for good, while a decoder left set up only gets ended at the acquire.
    std::unique_lock<std::mutex> locker(m_lock);
    bool decoding = m_setUp || m_busy;
    auto done = [this] { return !m_setUp && !m_busy; };
    auto grace = std::min(deadline, std::chrono::steady_clock::now() + kEndGrace);
    bool ended = m_changed.wait_until(locker, grace, done);
    // A decoder set up with no call in it needs nothing from the holder's thread, which may be
    // parked on a texture that never frees. The flag is down, so no new call starts, and the
    // release ends it here, with m_callLock held.
    bool selfEnded = false;
    if (!ended && m_setUp && !m_busy) {
        end(locker);
        selfEnded = true;
        ended = done();
    }
    if (!ended)
        ended = m_changed.wait_until(locker, deadline, done);
    m_flags.reachable.store(false);
    if (ended) {
        locker.unlock();
        if (decoding)
            OSReport("HardwareH264: the decoder ended %u ms into the release%s\n",
                static_cast<unsigned>(DecodePhase::milliseconds() - started),
                selfEnded ? ", by the release itself, the holder had not" : "");
        return;
    }
    m_needsSetup = true;
    ++m_giveUps;
    bool setUp = m_setUp;
    locker.unlock();
    std::string call = callState();
    std::string state = holder ? holder->decodeState() : std::string();
    OSReport("HardwareH264: the release stopped waiting after %u ms with the decoder %s, %s%s%s\n",
        static_cast<unsigned>(DecodePhase::milliseconds() - started), setUp ? "set up" : "not set up", call.c_str(),
        state.empty() ? "" : "; ", state.c_str());
}

void HardwareH264::foregroundAcquired()
{
    {
        std::lock_guard<std::mutex> calls(m_callLock);
        Holder* holder;
        {
            std::unique_lock<std::mutex> locker(m_lock);
            m_flags.reachable.store(true);
            // Left set up by a release that gave up. With a call still running it waits for the
            // lease's next setup or cleanup instead, which end it first. The foreground flag stays
            // down meanwhile, so this cleanup ends without a flush.
            if (m_setUp && !m_busy) {
                enter(locker);
                wiiu_decoder_cleanup();
                leave(locker);
                if (!m_reserved && !m_holder && !m_setUp)
                    wiiu_decoder_release();
            }
            m_flags.foreground.store(true);
            holder = m_holder;
            m_changed.notify_all();
        }
        if (holder)
            holder->setUpAgain();
    }
    tellListeners(true);
}

HardwareH264::Lease::~Lease()
{
    m_owner.giveBack();
}

int HardwareH264::Lease::setup(int width, int height, int buffers, size_t maxUnit)
{
    if (m_owner.m_setupHook)
        m_owner.m_setupHook(false);
    std::unique_lock<std::mutex> locker(m_owner.m_lock);
    if (m_owner.m_reserved && width > 0 && height > 0) {
        std::string over = fitOver(static_cast<uint32_t>(width), static_cast<uint32_t>(height), buffers, maxUnit);
        if (!over.empty()) {
            OSReport("HardwareH264: %dx%d with %d textures and %u-byte units is more than was set aside: %s\n", width, height,
                buffers, static_cast<unsigned>(maxUnit), over.c_str());
            return -1;
        }
    }
    for (;;) {
        m_owner.waitIdle(locker);
        if (!m_owner.m_flags.foreground.load()) {
            locker.unlock();
            if (m_owner.m_setupHook)
                m_owner.m_setupHook(true);
            return -1;
        }
        unsigned giveUps = m_owner.m_giveUps;
        m_owner.enter(locker);
        int result = wiiu_decoder_setup(width, height, buffers, maxUnit);
        m_owner.leave(locker);
        if (result)
            return -1;
        // A release that gave up while this ran leaves a decoder that can't be trusted, so it
        // goes again, which ends it first.
        if (m_owner.m_giveUps == giveUps) {
            m_owner.m_needsSetup = false;
            m_stats.reset();
            return 0;
        }
    }
}

namespace {

double seconds(OSTime ticks)
{
    return static_cast<double>(OSTicksToMicroseconds(ticks)) / 1e6;
}

} // namespace

int HardwareH264::Lease::takeOutput(int* index, double* timestamp)
{
    if (!wiiu_decoder_take_output(index, timestamp))
        return 0;
    m_stats.out(*timestamp, seconds(OSGetSystemTime()));
    return 1;
}

void HardwareH264::Lease::cleanup()
{
    std::unique_lock<std::mutex> locker(m_owner.m_lock);
    m_owner.end(locker);
}

bool HardwareH264::Lease::setUp() const
{
    std::lock_guard<std::mutex> locker(m_owner.m_lock);
    return m_owner.m_setUp;
}

int HardwareH264::Lease::decode(const uint8_t* unit, size_t length, int index, double timestamp)
{
    H264::PictureKind kind = H264::pictureKind(unit, length);
    std::unique_lock<std::mutex> locker(m_owner.m_lock);
    m_owner.waitIdle(locker);
    if (!m_owner.m_flags.foreground.load() || m_owner.m_needsSetup)
        return WIIU_DECODER_NOT_NOW;
    m_owner.enter(locker);
    OSTime began = OSGetSystemTime();
    int result = wiiu_decoder_decode(unit, length, index, timestamp);
    OSTime ended = OSGetSystemTime();
    m_owner.leave(locker);
    locker.unlock();
    if (result)
        return result;
    m_stats.decoded(kind, timestamp, seconds(ended - began), seconds(ended));
    std::string line;
    if (m_stats.line(seconds(ended), line))
        OSReport("h264_wiiu: %s\n", line.c_str());
    return result;
}

void HardwareH264::Lease::flush()
{
    std::unique_lock<std::mutex> locker(m_owner.m_lock);
    m_owner.waitIdle(locker);
    if (!m_owner.m_flags.foreground.load() || m_owner.m_needsSetup)
        return;
    m_owner.enter(locker);
    wiiu_decoder_flush();
    m_owner.leave(locker);
}

} // namespace Media
