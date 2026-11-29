#include "config.h"
#include "AudioLimitsWiiU.h"

#if ENABLE(VIDEO)
#include "HTMLAudioElement.h"
#include "HTMLMediaElement.h"
#endif
#include <coreinit/debug.h>
#include <cstdlib>

namespace WebCore::AudioLimitsWiiU {

unsigned environmentNumber(const char* name, unsigned fallback)
{
    const char* text = getenv(name);
    if (!text || !*text)
        return fallback;
    char* end = nullptr;
    unsigned long value = strtoul(text, &end, 10);
    return *end ? fallback : static_cast<unsigned>(value);
}

unsigned audioElements()
{
    static const unsigned limit = environmentNumber("MEDIA_AUDIO_ELEMENTS", 8);
    return limit;
}

unsigned audioContexts()
{
    static const unsigned limit = environmentNumber("WEB_AUDIO_CONTEXTS", 4);
    return limit;
}

#if ENABLE(VIDEO)
bool audioElementMayPlay(const HTMLMediaElement& element)
{
    unsigned limit = audioElements();
    if (!limit || !is<HTMLAudioElement>(element))
        return true;
    unsigned playing = 0;
    for (auto& other : HTMLMediaElement::allMediaElements()) {
        if (other.ptr() != &element && is<HTMLAudioElement>(other.get()) && !other->paused())
            ++playing;
    }
    if (playing < limit)
        return true;
    OSReport("media: an audio element's play() refused, %u play already (MEDIA_AUDIO_ELEMENTS=%u)\n", playing, limit);
    return false;
}
#endif

} // namespace WebCore::AudioLimitsWiiU
