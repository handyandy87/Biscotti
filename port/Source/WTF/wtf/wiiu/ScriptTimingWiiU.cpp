// WEBKIT_SCRIPT_TIMING's side in WTF, where both JavaScriptCore (parse done) and WebCore (start and
// end) can reach it. Main thread only: a worker's scripts never open an evaluation.

#include "config.h"

#include <coreinit/debug.h>
#include <stdlib.h>
#include <wtf/MainThread.h>
#include <wtf/MonotonicTime.h>
#include <wtf/NeverDestroyed.h>
#include "ScriptTiming.h"

namespace Biscotti {

bool scriptTimingEnabled()
{
    static const bool enabled = getenv("WEBKIT_SCRIPT_TIMING");
    return enabled;
}

static ScriptTimer& timer()
{
    static NeverDestroyed<ScriptTimer> timer;
    return timer;
}

static double nowMs()
{
    return MonotonicTime::now().secondsSinceEpoch().milliseconds();
}

void scriptTimingBegin(const char* kind, const char* url, unsigned bytes)
{
    if (isMainThread())
        timer().begin(kind, url, bytes, nowMs());
}

void scriptTimingParsed()
{
    if (isMainThread())
        timer().parsed(nowMs());
}

void scriptTimingEnd()
{
    if (!isMainThread())
        return;
    double now = nowMs();
    auto line = timer().end(now);
    if (!line.empty())
        OSReport("%s", line.c_str());
    line = timer().takeTotal(now);
    if (!line.empty())
        OSReport("%s", line.c_str());
}

} // namespace Biscotti
