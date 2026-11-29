#include "config.h"
#include "AudioFileReader.h"

#include "AudioBus.h"

#if ENABLE(WEB_AUDIO)

#include "AudioFile.h"
#include <cmath>
#include <coreinit/debug.h>
#include <cstring>
#include <wtf/MonotonicTime.h>

namespace WebCore {

// decodeAudioData, on WebKit's "Audio Decoder" thread: WAV, MP4 and M4A, MP3 and ADTS AAC, at the
// context's rate. Each channel's floats go into the bus and are freed one by one, so a long file
// is only ever about one and a half times its decoded size.
RefPtr<AudioBus> createBusFromInMemoryAudioFile(std::span<const uint8_t> data, bool mixToMono, float sampleRate)
{
    auto begin = MonotonicTime::now();
    Media::DecodedAudio audio;
    std::string error;
    if (!Media::decodeAudioFile(data.data(), data.size(), static_cast<uint32_t>(std::lround(sampleRate)), mixToMono, audio, error)) {
        OSReport("web audio: decodeAudioData refused %u bytes: %s\n", static_cast<unsigned>(data.size()), error.c_str());
        return nullptr;
    }
    size_t frames = audio.frames();
    auto channels = static_cast<unsigned>(audio.channels.size());
    auto bus = AudioBus::create(channels, frames);
    bus->setSampleRate(audio.sampleRate);
    for (unsigned channel = 0; channel < channels; ++channel) {
        std::memcpy(bus->channel(channel)->mutableData(), audio.channels[channel].data(), frames * sizeof(float));
        audio.channels[channel] = { };
    }
    OSReport("web audio: decodeAudioData made %u frames of %u channels at %u Hz from %u bytes in %.0f ms\n", static_cast<unsigned>(frames), channels,
        audio.sampleRate, static_cast<unsigned>(data.size()), (MonotonicTime::now() - begin).milliseconds());
    return bus;
}

} // namespace WebCore

#endif // ENABLE(WEB_AUDIO)
