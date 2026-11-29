/*
 * What the console decides about an app's Miiverse, outside of nn_olv: screen capture permission,
 * the title context the system reads, and the revival the loaded nn_olv points at. Each takes its
 * console calls as a table, so the Mac tests run them with stand-ins. Header only; nothing here is
 * linked into an app that doesn't call it.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

#include "Community.h"
#include "MiiverseHosts.h"

#ifdef __WIIU__
#include <coreinit/dynload.h>
#include <coreinit/title.h>
#include <malloc.h>
#include <nn/acp/client.h>
#include <nn/acp/title.h>
#include <cstring>
#endif

namespace Biscotti {
namespace Community {

// coreinit's permission word: 0x100 lets the Miiverse applet take the TV's last frame, 0x200 the
// GamePad's. The applet only takes a screen's frame with its bit set, and still needs GX2 to have
// kept a frame, so a set bit is no promise of a screenshot.
struct CapturePermission {
    bool tv { false };
    bool gamepad { false };
};

// coreinit's exports, none of them in wut's headers. Each setter returns whether both bits were set
// before the call, never a status. The Ex getter writes each screen's state to its own word; the
// helpers zero both first and take any nonzero value as set.
struct CaptureCalls {
    // Nonzero sets both bits, zero clears both.
    uint32_t (*set)(uint32_t both) { nullptr };
    uint32_t (*setEx)(uint32_t tv, uint32_t gamepad) { nullptr };
    void (*getEx)(uint32_t* tv, uint32_t* gamepad) { nullptr };
};

struct CaptureResult {
    // A setter ran. False when its export is missing.
    bool changed { false };
    // Both bits were set before the call, from the setter's return.
    bool bothBefore { false };
    // The Ex getter answered, so `effective` is read back, not assumed.
    bool readBack { false };
    CapturePermission effective;
};

inline CapturePermission readCapturePermission(const CaptureCalls& calls, bool* read = nullptr)
{
    CapturePermission state;
    if (read)
        *read = calls.getEx != nullptr;
    if (!calls.getEx)
        return state;
    uint32_t tv = 0;
    uint32_t gamepad = 0;
    calls.getEx(&tv, &gamepad);
    state.tv = tv != 0;
    state.gamepad = gamepad != 0;
    return state;
}

// Both screens on or both off, through the plain setter.
inline CaptureResult setCapturePermission(const CaptureCalls& calls, bool both)
{
    CaptureResult result;
    if (calls.set) {
        result.bothBefore = calls.set(both ? 1 : 0) != 0;
        result.changed = true;
    }
    result.effective = readCapturePermission(calls, &result.readBack);
    return result;
}

// Each screen on its own, through the Ex setter.
inline CaptureResult setCapturePermission(const CaptureCalls& calls, CapturePermission want)
{
    CaptureResult result;
    if (calls.setEx) {
        result.bothBefore = calls.setEx(want.tv ? 1 : 0, want.gamepad ? 1 : 0) != 0;
        result.changed = true;
    }
    result.effective = readCapturePermission(calls, &result.readBack);
    return result;
}

// "tv+gamepad", "tv", "gamepad" or "none", and "unknown" without a read back.
inline const char* captureLabel(const CaptureResult& result)
{
    if (!result.readBack)
        return "unknown";
    if (result.effective.tv)
        return result.effective.gamepad ? "tv+gamepad" : "tv";
    return result.effective.gamepad ? "gamepad" : "none";
}

// The app's title id and meta.xml olv_accesskey, as its build declared them. HOME's Miiverse button
// and nn_olv read the running title's own pair from the system; nothing the app passes replaces
// them, so a declaration only says what the build expects to find.
struct DeclaredTitle {
    bool declared { false };
    uint64_t titleId { 0 };
    uint32_t accessKey { 0 };
};

// biscotti_community_title in olv-import.cmake defines both macros for an app that asks for it.
constexpr DeclaredTitle declaredTitle()
{
#if defined(BISCOTTI_COMMUNITY_TITLE_ID) && defined(BISCOTTI_COMMUNITY_ACCESS_KEY)
    return { true, static_cast<uint64_t>(BISCOTTI_COMMUNITY_TITLE_ID), static_cast<uint32_t>(BISCOTTI_COMMUNITY_ACCESS_KEY) };
#else
    return { };
#endif
}

// The running title and its meta.xml, the way MCP and ACP give them to nn_olv.
struct TitleCalls {
    uint64_t (*titleId)() { nullptr };
    // ACPGetTitleMetaXml's result, 0 for success, with the meta's olv_accesskey in `accessKey`.
    int32_t (*accessKey)(uint64_t titleId, uint32_t* accessKey) { nullptr };
};

struct TitleContext {
    uint64_t titleId { 0 };
    uint32_t accessKey { 0 };
    // The meta read answered success. A key of 0 then means the meta has none.
    bool metaRead { false };
    // The meta read's own result, or -1 without the call.
    int32_t metaResult { -1 };
};

inline TitleContext readTitleContext(const TitleCalls& calls)
{
    TitleContext context;
    if (calls.titleId)
        context.titleId = calls.titleId();
    if (!calls.accessKey || !context.titleId)
        return context;
    uint32_t key = 0;
    context.metaResult = calls.accessKey(context.titleId, &key);
    context.metaRead = context.metaResult == 0;
    if (context.metaRead)
        context.accessKey = key;
    return context;
}

enum class TitleMatch {
    // The build declared nothing, so there's nothing to compare.
    NotDeclared,
    // No title id, or the meta didn't read.
    Unread,
    Matches,
    TitleDiffers,
    AccessKeyDiffers,
};

inline TitleMatch titleMatch(const DeclaredTitle& declared, const TitleContext& context)
{
    if (!declared.declared)
        return TitleMatch::NotDeclared;
    if (!context.titleId || !context.metaRead)
        return TitleMatch::Unread;
    if (context.titleId != declared.titleId)
        return TitleMatch::TitleDiffers;
    if (context.accessKey != declared.accessKey)
        return TitleMatch::AccessKeyDiffers;
    return TitleMatch::Matches;
}

// For the log. Never carries the key.
inline const char* titleMatchLine(TitleMatch match)
{
    switch (match) {
    case TitleMatch::NotDeclared:
        return "the build declares no title";
    case TitleMatch::Unread:
        return "the running title didn't read";
    case TitleMatch::Matches:
        return "the running title matches the build's";
    case TitleMatch::TitleDiffers:
        return "the running title id isn't the build's";
    case TitleMatch::AccessKeyDiffers:
        return "the running title's access key isn't the build's";
    }
    return "";
}

struct RevivalDetection {
    // One known service's host names turned up, and no other service's.
    bool conclusive { false };
    // None for Nintendo's host and for an inconclusive scan.
    Revival revival { Revival::None };
};

// The revival a scan of nn_olv's ranges points at. Nintendo's host is no revival. No host, or the
// hosts of more than one service, is inconclusive; both of Protarium's names are one service. A
// conclusive answer is the endpoint the library is set up for, not a sign that the revival is up or
// takes a feature.
inline RevivalDetection revivalFromScan(const HostScan& scan)
{
    RevivalDetection detection;
    switch (singleService(scan)) {
    case kNintendoService:
        detection.conclusive = true;
        break;
    case kProtaverseService:
        detection = { true, Revival::Protaverse };
        break;
    case kJuxtService:
        detection = { true, Revival::Juxt };
        break;
    case kRoseverseService:
        detection = { true, Revival::Roseverse };
        break;
    default:
        break;
    }
    return detection;
}

#ifdef __WIIU__
// coreinit's capture exports, looked up by name. coreinit is always loaded, so nothing is acquired.
inline CaptureCalls captureCalls()
{
    CaptureCalls calls;
    OSDynLoad_Module coreinit = nullptr;
    if (OSDynLoad_IsModuleLoaded("coreinit.rpl", &coreinit) != OS_DYNLOAD_OK || !coreinit)
        return calls;
    void* address = nullptr;
    if (OSDynLoad_FindExport(coreinit, OS_DYNLOAD_EXPORT_FUNC, "OSSetScreenCapturePermission", &address) == OS_DYNLOAD_OK)
        calls.set = reinterpret_cast<uint32_t (*)(uint32_t)>(address);
    address = nullptr;
    if (OSDynLoad_FindExport(coreinit, OS_DYNLOAD_EXPORT_FUNC, "OSSetScreenCapturePermissionEx", &address) == OS_DYNLOAD_OK)
        calls.setEx = reinterpret_cast<uint32_t (*)(uint32_t, uint32_t)>(address);
    address = nullptr;
    if (OSDynLoad_FindExport(coreinit, OS_DYNLOAD_EXPORT_FUNC, "OSGetScreenCapturePermissionEx", &address) == OS_DYNLOAD_OK)
        calls.getEx = reinterpret_cast<void (*)(uint32_t*, uint32_t*)>(address);
    return calls;
}

inline uint64_t runningTitleId()
{
    return OSGetTitleID();
}

// ACPGetTitleMetaXml wants a 64-byte aligned meta.
inline int32_t runningAccessKey(uint64_t titleId, uint32_t* accessKey)
{
    ACPInitialize();
    auto* meta = static_cast<ACPMetaXml*>(memalign(64, sizeof(ACPMetaXml)));
    if (!meta)
        return -1;
    memset(meta, 0, sizeof(ACPMetaXml));
    auto result = static_cast<int32_t>(ACPGetTitleMetaXml(titleId, meta));
    if (!result)
        *accessKey = meta->olv_accesskey;
    free(meta);
    return result;
}

inline TitleCalls titleCalls()
{
    TitleCalls calls;
    calls.titleId = runningTitleId;
    calls.accessKey = runningAccessKey;
    return calls;
}
#endif

} // namespace Community
} // namespace Biscotti
