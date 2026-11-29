#include "config.h"
#include "AudioDestinationWiiU.h"

#if ENABLE(WEB_AUDIO)

#include "AudioLimitsWiiU.h"
#include "AudioOutput.h"
#include "AudioUtilities.h"
#include "audio/Output.h"
#include "audio/Voices.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <coreinit/debug.h>
#include <wtf/Box.h>
#include <wtf/MainThread.h>
#include <wtf/MonotonicTime.h>
#include <wtf/threads/BinarySemaphore.h>

namespace WebCore {

// Four render quanta a wake, about 10.7 ms at 48 kHz.
static constexpr size_t framesPerWake = 4 * AudioUtilities::renderQuantumSize;
// How often a playing context logs how much of the audio core its graph takes.
static constexpr Seconds loadLinePeriod = 30_s;

// Contexts with a render thread now, for WEB_AUDIO_CONTEXTS. Only the main thread changes it. Each
// one plays through voices of its own, and AX mixes them.
static std::atomic<unsigned> renderingContexts;

// AX mixes at 48 kHz, so a context at that rate plays through voices that don't resample.
float AudioDestination::hardwareSampleRate()
{
    return Media::Audio::Output::kRate;
}

unsigned long AudioDestination::maxChannelCount()
{
    return 2;
}

Ref<AudioDestination> AudioDestination::create(const CreationOptions& options)
{
    return adoptRef(*new AudioDestinationWiiU(options));
}

AudioDestinationWiiU::AudioDestinationWiiU(const CreationOptions& options)
    : AudioDestination(options)
    , m_bus(AudioBus::create(std::clamp(options.numberOfOutputChannels, 1u, 2u), AudioUtilities::renderQuantumSize))
    , m_channels(std::clamp(options.numberOfOutputChannels, 1u, 2u))
{
}

AudioDestinationWiiU::~AudioDestinationWiiU()
{
    ASSERT(!m_thread);
}

unsigned AudioDestinationWiiU::framesPerBuffer() const
{
    return framesPerWake;
}

void AudioDestinationWiiU::start(Function<void(Function<void()>&&)>&& dispatchToRenderThread, CompletionHandler<void(bool)>&& completionHandler)
{
    ASSERT(isMainThread());
    {
        Locker locker { m_dispatchLock };
        m_dispatchToRenderThread = WTFMove(dispatchToRenderThread);
    }
    bool started = true;
    if (!m_thread) {
        unsigned limit = AudioLimitsWiiU::audioContexts();
        if (limit && renderingContexts >= limit) {
            OSReport("web audio: a context stays suspended and resume() fails, %u render already (WEB_AUDIO_CONTEXTS=%u)\n",
                renderingContexts.load(), limit);
            started = false;
        } else {
            ++renderingContexts;
            m_stopping = false;
            m_thread = Thread::create("Web Audio"_s, [this, protectedThis = Ref { *this }] {
                run();
            }, ThreadType::Audio);
        }
    }
    callOnMainThread([completionHandler = WTFMove(completionHandler), started]() mutable {
        completionHandler(started);
    });
}

void AudioDestinationWiiU::stop(CompletionHandler<void(bool)>&& completionHandler)
{
    ASSERT(isMainThread());
    if (RefPtr thread = std::exchange(m_thread, nullptr)) {
        m_stopping = true;
        thread->waitForCompletion();
        --renderingContexts;
    }
    {
        Locker locker { m_dispatchLock };
        m_dispatchToRenderThread = nullptr;
    }
    callOnMainThread([completionHandler = WTFMove(completionHandler)]() mutable {
        completionHandler(true);
    });
}

void AudioDestinationWiiU::run()
{
    if (auto abandoned = std::exchange(m_abandoned, nullptr)) {
        OSReport("web audio: waiting for the worklet's render from before the stop\n");
        while (!abandoned->waitFor(50_ms)) {
            if (m_stopping) {
                m_abandoned = WTFMove(abandoned);
                return;
            }
        }
    }
    m_samples.assign(framesPerWake * m_channels, 0);
    static const bool output = AudioLimitsWiiU::environmentNumber("WEB_AUDIO_OUTPUT", 1);
    if (output) {
        Media::AudioOutput audioOutput;
        if (play(audioOutput))
            return;
    } else
        OSReport("web audio: a context renders at %.0f Hz into nothing (WEB_AUDIO_OUTPUT=0)\n", sampleRate());
    pace();
}

// Keeps what's queued between the ahead mark less a wake and the mark, and sleeps until a wake's
// worth has played. The voices only start once the first wakes are in.
bool AudioDestinationWiiU::play(Media::AudioOutput& output)
{
    static const unsigned aheadMilliseconds = AudioLimitsWiiU::environmentNumber("WEB_AUDIO_AHEAD_MS", 40);
    auto rate = static_cast<uint32_t>(std::lround(sampleRate()));
    if (!output.open(rate, m_channels)) {
        OSReport("web audio: no output, %s, so a context renders into nothing\n", output.error().c_str());
        return false;
    }
    // Half the ring at most, which is about 170 ms at 48 kHz.
    size_t ahead = std::clamp<size_t>(static_cast<size_t>(rate) * aheadMilliseconds / 1000, 2 * framesPerWake, 8192);
    OSReport("web audio: a context plays at %u Hz, %u channels, %u frames ahead, %u AX voices out, %u contexts render\n", rate, m_channels,
        static_cast<unsigned>(ahead), static_cast<unsigned>(Media::Audio::Voices::shared().voices()), renderingContexts.load());

    bool playing = false;
    unsigned underrunsLogged = 0;
    // Frames played by the outputs before the one open now.
    uint64_t playedBefore = 0;
    auto lastLoadLine = MonotonicTime::now();
    while (!m_stopping) {
        // A voice AX took back holds the output's clock, so the graph goes on with fresh voices.
        if (output.lost()) {
            playedBefore += output.played();
            output.close();
            playing = false;
            if (!output.open(rate, m_channels)) {
                OSReport("web audio: AX took back a voice and no output opens again, %s, so the context renders into nothing\n",
                    output.error().c_str());
                return false;
            }
            OSReport("web audio: AX took back a voice, the output opened again after %llu frames\n",
                static_cast<unsigned long long>(playedBefore));
            continue;
        }
        size_t queued = output.queued();
        if (queued + framesPerWake <= ahead && output.space() >= framesPerWake) {
            renderWake(playedBefore + output.played());
            output.write(m_samples.data(), framesPerWake);
            continue;
        }
        if (!playing) {
            output.play();
            playing = true;
        }
        if (output.underruns() > underrunsLogged && underrunsLogged < 5) {
            underrunsLogged = output.underruns();
            OSReport("web audio: AX caught up with the graph, %u times now\n", underrunsLogged);
        }
        auto now = MonotonicTime::now();
        if (now - lastLoadLine >= loadLinePeriod && m_quanta) {
            double quantum = AudioUtilities::renderQuantumSize / static_cast<double>(rate);
            OSReport("web audio: the graph takes %.1f%% of the audio core, longest quantum %.2f ms of %.2f, %u underruns, %u AX voices out\n",
                100 * m_renderTime.seconds() / (m_quanta * quantum), m_longestQuantum.milliseconds(), quantum * 1000, output.underruns(),
                static_cast<unsigned>(Media::Audio::Voices::shared().voices()));
            lastLoadLine = now;
            m_renderTime = { };
            m_longestQuantum = { };
            m_quanta = 0;
        }
        // While the voices are stopped for HOME nothing plays, so it checks back now and then.
        size_t over = queued + framesPerWake > ahead ? queued + framesPerWake - ahead : 0;
        size_t wait = output.held() ? framesPerWake : std::clamp<size_t>(over, AudioUtilities::renderQuantumSize, framesPerWake);
        sleep(Seconds(wait / static_cast<double>(rate)));
    }
    OSReport("web audio: a context stopped after %llu frames, %u underruns\n", static_cast<unsigned long long>(m_framesRendered),
        output.underruns());
    output.close();
    return true;
}

// Paced by the clock, not by how long a wake takes, so the context keeps real time. After a stall
// of more than a second it starts again from now rather than rendering the whole gap at once.
void AudioDestinationWiiU::pace()
{
    auto wakeLength = Seconds(framesPerWake / static_cast<double>(sampleRate()));
    auto nextWake = MonotonicTime::now();
    while (!m_stopping) {
        renderWake(m_framesRendered);
        nextWake += wakeLength;
        auto now = MonotonicTime::now();
        if (now - nextWake > 1_s)
            nextWake = now;
        else if (nextWake > now)
            sleep(nextWake - now);
    }
}

void AudioDestinationWiiU::renderWake(uint64_t playedFrames)
{
    Box<BinarySemaphore> done;
    {
        Locker locker { m_dispatchLock };
        if (m_dispatchToRenderThread) {
            done = Box<BinarySemaphore>::create();
            m_dispatchToRenderThread([protectedThis = Ref { *this }, done, playedFrames] {
                protectedThis->renderQuanta(playedFrames);
                done->signal();
            });
        }
    }
    if (!done) {
        renderQuanta(playedFrames);
        return;
    }
    // The worklet's thread can be busy with script, so it keeps checking for stop() while it waits.
    while (!done->waitFor(50_ms)) {
        if (m_stopping) {
            m_abandoned = WTFMove(done);
            return;
        }
    }
}

void AudioDestinationWiiU::renderQuanta(uint64_t playedFrames)
{
    double rate = sampleRate();
    for (size_t offset = 0; offset < framesPerWake; offset += AudioUtilities::renderQuantumSize) {
        auto begin = MonotonicTime::now();
        AudioIOPosition position { Seconds((playedFrames + offset) / rate), begin };
        callRenderCallback(m_bus.get(), AudioUtilities::renderQuantumSize, position);
        int16_t* out = m_samples.data() + offset * m_channels;
        for (unsigned channel = 0; channel < m_channels; ++channel) {
            const float* samples = m_bus->channel(channel)->data();
            for (size_t frame = 0; frame < AudioUtilities::renderQuantumSize; ++frame)
                out[frame * m_channels + channel] = static_cast<int16_t>(std::clamp(samples[frame], -1.0f, 1.0f) * 32767.0f);
        }
        m_framesRendered += AudioUtilities::renderQuantumSize;
        auto took = MonotonicTime::now() - begin;
        m_renderTime += took;
        m_longestQuantum = std::max(m_longestQuantum, took);
        ++m_quanta;
    }
}

} // namespace WebCore

#endif // ENABLE(WEB_AUDIO)
