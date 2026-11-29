#include "config.h"
#include "AudioBus.h"

#if ENABLE(WEB_AUDIO)

#include "AudioFileReader.h"
#include "AudioLimitsWiiU.h"
#include <coreinit/debug.h>
#include <cstring>

namespace WebCore {

// Composite.wav, compiled into the data area from HRTFDataWiiU.cpp, which PlatformWiiU.cmake
// writes.
extern const unsigned char hrtfCompositeWav[];
extern const size_t hrtfCompositeWavSize;

// The HRTF database a PannerNode's HRTF mode renders with. WEB_AUDIO_HRTF=0 leaves it out, and
// then that mode renders silence.
RefPtr<AudioBus> AudioBus::loadPlatformResource(const char* name, float sampleRate)
{
    static const bool hrtf = AudioLimitsWiiU::environmentNumber("WEB_AUDIO_HRTF", 1);
    if (strcmp(name, "Composite") || !hrtf) {
        OSReport("web audio: no %s resource%s\n", name, hrtf ? "" : " (WEB_AUDIO_HRTF=0)");
        return nullptr;
    }
    return createBusFromInMemoryAudioFile(std::span { hrtfCompositeWav, hrtfCompositeWavSize }, false, sampleRate);
}

} // namespace WebCore

#endif // ENABLE(WEB_AUDIO)
