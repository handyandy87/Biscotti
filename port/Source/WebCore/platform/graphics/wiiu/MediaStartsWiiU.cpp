#include "config.h"
#include "MediaStartsWiiU.h"

#if ENABLE(VIDEO)
#include "Document.h"
#include "HTMLMediaElement.h"
#include "NodeInlines.h"
#include "StartRule.h"
#include "UserGestureIndicator.h"
#include <coreinit/debug.h>
#include <cstdio>
#include <wtf/MonotonicTime.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/WeakHashSet.h>
#endif

namespace WebCore::MediaStartsWiiU {

static bool& needGesture()
{
    static bool need;
    return need;
}

void setNeedGesture(bool need)
{
    needGesture() = need;
}

// Seconds after the app's own input that a start counts as asked for, 0 for none.
static double& inputWindow()
{
    static double seconds;
    return seconds;
}

void setInputWindow(double seconds)
{
    inputWindow() = seconds > 0 ? seconds : 0;
}

bool replacesWebKitRule()
{
    return inputWindow() > 0;
}

#if ENABLE(VIDEO)
struct AppInput {
    const char* what { nullptr };
    MonotonicTime at;
};

static AppInput& lastInput()
{
    static AppInput input;
    return input;
}
#endif

void noteInput(const char* what)
{
#if ENABLE(VIDEO)
    if (inputWindow() > 0)
        lastInput() = { what, MonotonicTime::now() };
#else
    UNUSED_PARAM(what);
#endif
}

#if ENABLE(VIDEO)
// Elements a gesture has played or loaded. They stay unlocked for good.
static WeakHashSet<HTMLMediaElement>& unlocked()
{
    static NeverDestroyed<WeakHashSet<HTMLMediaElement>> elements;
    return elements;
}

// A touch, a click or a key the page is handling, and what runs within a second of one: a timer or
// a promise callback it set up. A fetch's answer WebKit hands the gesture on to for 10 s counts
// only inside that second, the console browser's timer window.
bool gesture()
{
    if (!UserGestureIndicator::processingUserGestureForMedia())
        return false;
    RefPtr token = UserGestureIndicator::currentUserGesture();
    return token && !token->hasExpired(UserGestureToken::maximumIntervalForUserGestureForwarding);
}

void noteGesture(const HTMLMediaElement& element)
{
    if ((needGesture() || inputWindow()) && gesture())
        unlocked().add(const_cast<HTMLMediaElement&>(element));
}

// The app's input within the window, or null.
static const char* recentInput(double& secondsAgo)
{
    auto& input = lastInput();
    if (!inputWindow() || !input.what)
        return nullptr;
    secondsAgo = (MonotonicTime::now() - input.at).seconds();
    return secondsAgo <= inputWindow() ? input.what : nullptr;
}

bool mayPlay(const HTMLMediaElement& element)
{
    if (!needGesture() && !inputWindow())
        return true;
    Ref document = element.document();
    Media::StartRule::Ask ask;
    ask.paused = element.paused();
    ask.gesture = gesture();
    double secondsAgo = 0;
    const char* input = ask.gesture ? nullptr : recentInput(secondsAgo);
    ask.gesture = ask.gesture || input;
    ask.unlocked = unlocked().contains(element);
    ask.mediaDocument = document->isMediaDocument() && !document->ownerElement();
    if (ask.paused && ask.gesture && !ask.unlocked) {
        unlocked().add(const_cast<HTMLMediaElement&>(element));
        auto id = static_cast<unsigned long long>(element.identifier().toUInt64());
        if (input)
            OSReport("media: gesture: %s %.1f s before, element %llu unlocked\n", input, secondsAgo, id);
        else
            OSReport("media: gesture: the page is handling one, element %llu unlocked\n", id);
    }
    return Media::StartRule::mayPlay(ask);
}

void refused(const HTMLMediaElement& element, const char* by)
{
    char last[64] = "";
    auto& input = lastInput();
    if (inputWindow() && input.what)
        snprintf(last, sizeof(last), ", last input %s %.1f s before", input.what, (MonotonicTime::now() - input.at).seconds());
    OSReport("media: play refused, no gesture (element %llu, %s%s, %s%s)\n", static_cast<unsigned long long>(element.identifier().toUInt64()),
        element.isVideo() ? "<video>" : "<audio>", element.muted() ? ", muted" : "", by, last);
}
#endif

} // namespace WebCore::MediaStartsWiiU
