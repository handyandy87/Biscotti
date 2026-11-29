#include "config.h"
#include "AudioSourceProviderWiiU.h"

#if ENABLE(WEB_AUDIO) && ENABLE(VIDEO)

#include "AudioBus.h"
#include "AudioLimitsWiiU.h"
#include "AudioTap.h"
#include <coreinit/debug.h>
#include <wtf/MainThread.h>
#include <wtf/TZoneMallocInlines.h>

namespace WebCore {

WTF_MAKE_TZONE_ALLOCATED_IMPL(AudioSourceProviderWiiU);

std::unique_ptr<AudioSourceProviderWiiU> AudioSourceProviderWiiU::create(TapChanged&& tapChanged)
{
    static const bool enabled = AudioLimitsWiiU::environmentNumber("WEB_AUDIO_ELEMENT_SOURCE", 1);
    if (!enabled)
        return nullptr;
    return makeUnique<AudioSourceProviderWiiU>(WTFMove(tapChanged));
}

AudioSourceProviderWiiU::AudioSourceProviderWiiU(TapChanged&& tapChanged)
    : m_tapChanged(WTFMove(tapChanged))
    // The same as AudioDestinationWiiU's, so what the graph plays comes out when the voices would.
    , m_lead(AudioLimitsWiiU::environmentNumber("WEB_AUDIO_AHEAD_MS", 40) / 1000.0)
{
}

AudioSourceProviderWiiU::~AudioSourceProviderWiiU() = default;

void AudioSourceProviderWiiU::provideInput(AudioBus& bus, size_t framesToProcess)
{
    Media::AudioTap* tap = m_reading.load(std::memory_order_acquire);
    unsigned channels = bus.numberOfChannels();
    if (!tap || !channels || channels > 2) {
        bus.zero();
        return;
    }
    float* outputs[2] = { };
    for (unsigned channel = 0; channel < channels; ++channel)
        outputs[channel] = bus.channel(channel)->mutableData();
    tap->read(outputs, channels, framesToProcess, m_lead);
}

void AudioSourceProviderWiiU::setClient(WeakPtr<AudioSourceProviderClient>&& client)
{
    ASSERT(isMainThread());
    if (m_client.get() == client.get() && m_taken == !!client)
        return;
    m_client = WTFMove(client);
    if (m_client) {
        if (!m_tap)
            m_tap = std::make_shared<Media::AudioTap>();
        m_reading.store(m_tap.get(), std::memory_order_release);
        // A new node hasn't heard the format.
        m_toldRate = 0;
        m_toldChannels = 0;
        if (!m_taken) {
            m_taken = true;
            OSReport("media: a Web Audio graph takes an element's audio\n");
            m_tapChanged(m_tap);
        }
        update();
        return;
    }
    giveBack();
}

void AudioSourceProviderWiiU::giveBack()
{
    if (!m_taken)
        return;
    m_taken = false;
    m_reading.store(nullptr, std::memory_order_release);
    OSReport("media: an element's audio goes back to its voices (the graph's reads: %u jumps, %u holds, %u underruns)\n",
        m_tap->jumps(), m_tap->holds(), m_tap->underruns());
    m_tapChanged(nullptr);
}

std::shared_ptr<Media::AudioTap> AudioSourceProviderWiiU::taken() const
{
    return m_taken ? m_tap : nullptr;
}

void AudioSourceProviderWiiU::update()
{
    ASSERT(isMainThread());
    // A node that went without saying so.
    if (m_taken && !m_client)
        giveBack();
    if (!m_taken)
        return;
    uint32_t rate = 0;
    uint32_t channels = 0;
    if (!m_tap->format(rate, channels) || (rate == m_toldRate && channels == m_toldChannels))
        return;
    m_toldRate = rate;
    m_toldChannels = channels;
    OSReport("media: the graph gets the element's audio at %u Hz, %u channels\n", rate, channels);
    m_client->setFormat(channels, rate);
}

} // namespace WebCore

#endif // ENABLE(WEB_AUDIO) && ENABLE(VIDEO)
