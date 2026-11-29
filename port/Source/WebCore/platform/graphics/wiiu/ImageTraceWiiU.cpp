#include "config.h"
#include "ImageTraceWiiU.h"

#include "ImageDecodeThreadWiiU.h"
#include "ImageTraceTextWiiU.h"
#include "ResourceError.h"
#include "ResourceResponse.h"
#include "SharedBuffer.h"
#include "Timer.h"
#include <algorithm>
#include <cstdarg>
#include <coreinit/debug.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <wiiucompat.h>
#include <wtf/MonotonicTime.h>
#include <wtf/URL.h>
#include <wtf/Vector.h>
#include <wtf/text/MakeString.h>

namespace WebCore::ImageTrace {

namespace {

constexpr unsigned ticksPerLine = 10;
constexpr unsigned eventLinesPerLine = 8;
constexpr size_t mostFailureKinds = 4;

using ImageTraceText::Mode;

struct FailureKind {
    String host;
    String reason;
    unsigned count { 0 };
};

struct Counts {
    unsigned loadsStarted { 0 };
    unsigned loaded { 0 };
    unsigned failed { 0 };
    unsigned canceled { 0 };
    unsigned decodesPosted { 0 };
    unsigned decodesBack { 0 };
    unsigned decodesEmpty { 0 };
    unsigned decodesDropped { 0 };
    unsigned redrawn { 0 };
    ImageTraceText::InlineDecodes inlineDecodes;
    Seconds longestWait;
    Seconds longestRun;
    unsigned told { 0 };
    unsigned toldNobody { 0 };
    unsigned drawn { 0 };
    unsigned notDrawn { 0 };
    unsigned eventLines { 0 };
    unsigned eventLinesLeftOut { 0 };
    Vector<FailureKind> failures;
    unsigned otherFailures { 0 };

    bool any() const { return loadsStarted || loaded || failed || canceled || decodesPosted || decodesBack || inlineDecodes.any() || told || notDrawn; }
};

struct Watched {
    const void* image { nullptr };
    String where;
    unsigned clients { 0 };
    bool operator==(const Watched& other) const { return image == other.image; }
};

struct State {
    Mode mode { Mode::Capped };
    Counts counts;
    ImageDecodePolicy::DrawWatch<Watched> watch;
    unsigned ticks { 0 };
    unsigned quietLines { 0 };
    Timer timer { [] { tick(); } };

    static void tick();
};

State& state()
{
    static State* state = [] {
        auto* state = new State;
        state->mode = ImageTraceText::modeFromValue(getenv("WEBKIT_IMAGE_TRACE"), wiiu_diag_trace_enabled(nullptr));
        return state;
    }();
    return *state;
}

// Host and path, never the query. A data URL is its media type, none of its payload.
String where(const URL& url)
{
    auto text = url.string().utf8();
    if (auto label = ImageTraceText::dataURLLabelLength(text.data(), text.length()))
        return String::fromUTF8(std::string(text.data(), label).c_str());
    return makeString(url.host(), url.path().left(160));
}

void keepGoing(State& trace)
{
    if (!trace.timer.isActive())
        trace.timer.startRepeating(1_s);
}

void eventLine(const char* format, ...) __attribute__((format(printf, 1, 2)));
void eventLine(const char* format, ...)
{
    auto& trace = state();
    if (trace.mode == Mode::Capped && trace.counts.eventLines >= eventLinesPerLine) {
        ++trace.counts.eventLinesLeftOut;
        return;
    }
    ++trace.counts.eventLines;
    char line[320];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    OSReport("images: %s\n", line);
}

void countFailure(Counts& counts, const String& host, const String& reason)
{
    for (auto& kind : counts.failures) {
        if (kind.host == host && kind.reason == reason) {
            ++kind.count;
            return;
        }
    }
    if (counts.failures.size() >= mostFailureKinds) {
        ++counts.otherFailures;
        return;
    }
    counts.failures.append({ host, reason, 1 });
}

void printLine(Counts& counts)
{
    char line[640];
    size_t used = snprintf(line, sizeof(line), "images: %u loads started, %u loaded, %u failed, %u canceled; decodes on the thread: %u posted, "
        "%u back (%u empty, %u dropped, %u redrawn after late data), %u waiting, longest wait %.0f ms, longest run %.0f ms; "
        "%u told, %u told nobody, %u drawn after, %u not drawn within 1 s",
        counts.loadsStarted, counts.loaded, counts.failed, counts.canceled, counts.decodesPosted, counts.decodesBack, counts.decodesEmpty,
        counts.decodesDropped, counts.redrawn, static_cast<unsigned>(ImageDecodeThread::waiting()), counts.longestWait.milliseconds(),
        counts.longestRun.milliseconds(), counts.told, counts.toldNobody, counts.drawn, counts.notDrawn);
    if (counts.inlineDecodes.any() && used < sizeof(line)) {
        used += snprintf(line + used, sizeof(line) - used, "; ");
        used += counts.inlineDecodes.format(line + used, sizeof(line) - used);
    }
    for (size_t index = 0; index < counts.failures.size() && used < sizeof(line); ++index) {
        auto& kind = counts.failures[index];
        used += snprintf(line + used, sizeof(line) - used, "%s %s %s x%u", index ? "," : "; failures:", kind.host.utf8().data(),
            kind.reason.utf8().data(), kind.count);
    }
    if (counts.otherFailures && used < sizeof(line))
        used += snprintf(line + used, sizeof(line) - used, ", %u more", counts.otherFailures);
    if (counts.eventLinesLeftOut && used < sizeof(line))
        snprintf(line + used, sizeof(line) - used, "; %u event lines left out", counts.eventLinesLeftOut);
    OSReport("%s\n", line);
}

String reasonFor(int httpStatus, const ResourceError& error, bool decodeError)
{
    if (httpStatus >= 400)
        return makeString("HTTP "_s, httpStatus);
    if (decodeError)
        return "not an image it can decode"_s;
    if (error.isCancellation())
        return "canceled"_s;
    if (error.isTimeout())
        return makeString("timed out, curl: "_s, error.errorCode());
    if (error.isAccessControl())
        return "blocked by access control"_s;
    if (!error.isNull())
        return makeString("curl: "_s, error.errorCode());
    return "failed with no error"_s;
}

} // namespace

void State::tick()
{
    auto& trace = state();
    trace.watch.overdue(MonotonicTime::now().secondsSinceEpoch().value(), [&](const Watched& watched, double since) {
        ++trace.counts.notDrawn;
        eventLine("told %u client%s %.1f s ago a decode finished, not drawn since: %s", watched.clients, watched.clients == 1 ? "" : "s",
            since, watched.where.utf8().data());
    });
    if (++trace.ticks < ticksPerLine)
        return;
    trace.ticks = 0;
    if (trace.counts.any())
        printLine(trace.counts);
    bool quiet = !trace.counts.any();
    trace.counts = { };
    // Nothing for a while and nothing watched, so the timer stops until the next event.
    if (quiet && trace.watch.empty())
        trace.timer.stop();
}

bool isOn()
{
    return state().mode != Mode::Off;
}

const char* describe()
{
    switch (state().mode) {
    case Mode::Off:
        return "off (WEBKIT_IMAGE_TRACE=1 for event lines)";
    case Mode::Every:
        return "on, every event's line (WEBKIT_IMAGE_TRACE=1)";
    case Mode::Capped:
        break;
    }
    return "on, an images: line every 10 s and 8 event lines at most in each";
}

void loadStarted()
{
    auto& trace = state();
    if (trace.mode == Mode::Off)
        return;
    ++trace.counts.loadsStarted;
    keepGoing(trace);
}

void loaded()
{
    auto& trace = state();
    if (trace.mode == Mode::Off)
        return;
    ++trace.counts.loaded;
    keepGoing(trace);
}

void loadFailed(const URL& url, const ResourceResponse& response, const ResourceError& error, const FragmentedSharedBuffer* data, bool decodeError)
{
    auto& trace = state();
    if (trace.mode == Mode::Off)
        return;
    ++trace.counts.failed;
    int httpStatus = response.httpStatusCode();
    auto reason = reasonFor(httpStatus, error, decodeError);
    countFailure(trace.counts, url.host().toString(), reason);
    // The first four bytes say what the body is: ffd8ffe0 JPEG, 89504e47 PNG, 52494646 RIFF (WebP),
    // 7b22... JSON.
    uint8_t head[4] = { };
    size_t bytes = data ? data->size() : 0;
    if (bytes)
        data->copyTo(std::span<uint8_t>(head, std::min<size_t>(bytes, sizeof(head))));
    auto type = response.mimeType();
    eventLine("failed: %s: %s (status %d, %s, %zu bytes, starts %02x%02x%02x%02x)", where(url).utf8().data(), reason.utf8().data(),
        httpStatus, type.isEmpty() ? "no content type" : type.utf8().data(), bytes, head[0], head[1], head[2], head[3]);
    keepGoing(trace);
}

void loadCanceled(const URL& url)
{
    auto& trace = state();
    if (trace.mode == Mode::Off)
        return;
    ++trace.counts.canceled;
    eventLine("canceled by the loader: %s", where(url).utf8().data());
    keepGoing(trace);
}

void decodePosted()
{
    auto& trace = state();
    if (trace.mode == Mode::Off)
        return;
    ++trace.counts.decodesPosted;
    keepGoing(trace);
}

void decodeLanded(const CString& source, Seconds waited, Seconds took, bool hasImage, ImageDecodePolicy::Landing landing)
{
    auto& trace = state();
    if (trace.mode == Mode::Off)
        return;
    auto& counts = trace.counts;
    ++counts.decodesBack;
    counts.longestWait = std::max(counts.longestWait, waited);
    counts.longestRun = std::max(counts.longestRun, took);
    if (!hasImage)
        ++counts.decodesEmpty;
    if (landing == ImageDecodePolicy::Landing::Drop) {
        ++counts.decodesDropped;
        if (trace.mode == Mode::Every)
            eventLine("decode dropped, its image moved on: %s", where(URL { String::fromUTF8(source.data()) }).utf8().data());
    } else if (landing == ImageDecodePolicy::Landing::FinishAndRedraw) {
        ++counts.redrawn;
        eventLine("decode came back empty and the rest of the data came since, clients told to paint again: %s",
            where(URL { String::fromUTF8(source.data()) }).utf8().data());
    } else if (!hasImage)
        eventLine("decode came back empty with all the data there: %s", where(URL { String::fromUTF8(source.data()) }).utf8().data());
    keepGoing(trace);
}

void decodedInline(Seconds took, uint64_t pixels)
{
    auto& trace = state();
    if (trace.mode == Mode::Off)
        return;
    trace.counts.inlineDecodes.add(took.milliseconds(), pixels);
    keepGoing(trace);
}

void told(const void* image, const URL& url, unsigned clients, bool complete)
{
    auto& trace = state();
    if (trace.mode == Mode::Off)
        return;
    ++trace.counts.told;
    if (!clients) {
        ++trace.counts.toldNobody;
        if (trace.mode == Mode::Every)
            eventLine("a decode finished and no client was waiting: %s", where(url).utf8().data());
    } else if (complete)
        trace.watch.told({ image, where(url), clients }, MonotonicTime::now().secondsSinceEpoch().value());
    keepGoing(trace);
}

void drawn(const void* image)
{
    auto& trace = state();
    if (trace.mode == Mode::Off || trace.watch.empty())
        return;
    if (trace.watch.drawn({ image, { }, 0 }))
        ++trace.counts.drawn;
}

void forget(const void* image)
{
    auto& trace = state();
    if (trace.mode == Mode::Off || trace.watch.empty())
        return;
    trace.watch.drawn({ image, { }, 0 });
}

} // namespace WebCore::ImageTrace
