// How much sound a page can make at once on the console, and the env.txt switches that change it:
// MEDIA_AUDIO_ELEMENTS audio elements playing (8) and WEB_AUDIO_CONTEXTS AudioContexts rendering
// (4), 0 for no limit. Every audio element and every context decodes or renders on the audio core,
// so what runs out first is that core's time, not AX's voices. The limits count the whole process,
// which is one page in Biscotti Web.

#pragma once

namespace WebCore {

class HTMLMediaElement;

namespace AudioLimitsWiiU {

unsigned audioElements();
unsigned audioContexts();

// Whether element can start playing with the audio elements playing now. Logs when it can't, and
// play() rejects with NotAllowedError then.
bool audioElementMayPlay(const HTMLMediaElement&);

// A number from the environment, or fallback when it's unset or isn't one.
unsigned environmentNumber(const char* name, unsigned fallback);

} // namespace AudioLimitsWiiU

} // namespace WebCore
