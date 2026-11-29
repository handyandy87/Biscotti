// An AudioContext's output: a thread on the audio core renders the graph a few quanta ahead of
// what AX is playing and writes it as 16-bit samples into an AudioOutput of its own, two AX voices
// that play to the TV and the GamePad. With an AudioWorklet the graph renders on the worklet's
// thread and this one waits for it. The voices stop while the app is without the foreground, and
// so does the context's clock.
//
// env.txt: WEB_AUDIO_AHEAD_MS sets how far ahead of AX it writes (40), WEB_AUDIO_OUTPUT=0 renders
// and drops the samples the way it did before there was an output, and WEB_AUDIO_CONTEXTS sets
// how many contexts render at once (4), each through voices of its own. A context past that stays
// suspended and its resume() fails.

#pragma once

#if ENABLE(WEB_AUDIO)

#include "AudioDestination.h"
#include <atomic>
#include <vector>
#include <wtf/Box.h>
#include <wtf/Lock.h>
#include <wtf/RefCounted.h>
#include <wtf/Threading.h>
#include <wtf/threads/BinarySemaphore.h>

namespace Media {
class AudioOutput;
}

namespace WebCore {

class AudioDestinationWiiU final : public AudioDestination, public ThreadSafeRefCounted<AudioDestinationWiiU> {
public:
    explicit AudioDestinationWiiU(const CreationOptions&);
    ~AudioDestinationWiiU();

    void ref() const final { ThreadSafeRefCounted::ref(); }
    void deref() const final { ThreadSafeRefCounted::deref(); }

    void start(Function<void(Function<void()>&&)>&& dispatchToRenderThread, CompletionHandler<void(bool)>&&) final;
    void stop(CompletionHandler<void(bool)>&&) final;
    bool isPlaying() final { return !!m_thread; }
    unsigned framesPerBuffer() const final;

private:
    void run();
    // Plays through output until stop(). Returns false if output can't open.
    bool play(Media::AudioOutput&);
    // Keeps the clock with no output, for WEB_AUDIO_OUTPUT=0 or when AX has no voices to give.
    void pace();
    // Renders a wake's quanta, on the worklet's thread when there is one, into m_samples.
    void renderWake(uint64_t playedFrames);
    void renderQuanta(uint64_t playedFrames);

    Ref<AudioBus> m_bus;
    RefPtr<Thread> m_thread;
    std::atomic<bool> m_stopping { false };
    uint64_t m_framesRendered { 0 };
    unsigned m_channels { 2 };
    // A wake's samples, interleaved.
    std::vector<int16_t> m_samples;
    // Rendering time and quanta since the last load line, and the longest quantum.
    Seconds m_renderTime;
    Seconds m_longestQuantum;
    unsigned m_quanta { 0 };

    // A render on the worklet's thread that a stop() stopped waiting for. The next run() waits for it
    // before it touches m_samples. Only the audio thread touches it, and stop() joins that thread.
    Box<BinarySemaphore> m_abandoned;

    Lock m_dispatchLock;
    Function<void(Function<void()>&&)> m_dispatchToRenderThread WTF_GUARDED_BY_LOCK(m_dispatchLock);
};

} // namespace WebCore

#endif // ENABLE(WEB_AUDIO)
