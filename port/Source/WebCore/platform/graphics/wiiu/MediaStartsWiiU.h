// Whether a page's <video> and <audio> need a touch or a button press behind every start, the rule
// in media/StartRule.h. The app turns it on with Biscotti::setMediaNeedsGesture, or with
// Biscotti::setMediaInputWindow, which also lets its own input count; with neither, WebKit's own
// settings decide, as they always have. Everything here runs on the main thread.

#pragma once

namespace WebCore {

class HTMLMediaElement;

namespace MediaStartsWiiU {

WEBCORE_EXPORT void setNeedGesture(bool);
// Lets the app's own input stand for a gesture: a start within seconds of an A press or a tap the
// app hands the page counts as asked for, and unlocks the element. Above 0 it also takes the place of
// WebKit's own gesture settings on pages made after it, the rule above deciding alone. 0 is off.
WEBCORE_EXPORT void setInputWindow(double seconds);
WEBCORE_EXPORT bool replacesWebKitRule();
// The app handed the page an A press or a tap, what naming it in the log line.
WEBCORE_EXPORT void noteInput(const char* what);

// Whether element may change to playing now. play() rejects with NotAllowedError when it may not,
// the element staying paused. WebKit asks this for more than a start, choosing which element the
// controls go with among them, so it doesn't log.
bool mayPlay(const HTMLMediaElement&);
// A start of element was refused for want of a gesture: by is what asked, play() or autoplay. Logs
// it with the element's id, the one the app's commands name it by.
void refused(const HTMLMediaElement&, const char* by);
// A touch, a click or a key the page is handling, or what runs within a second of one.
WEBCORE_EXPORT bool gesture();
// A load of element is starting. A touch or a button press behind it unlocks the element.
void noteGesture(const HTMLMediaElement&);

} // namespace MediaStartsWiiU

} // namespace WebCore
