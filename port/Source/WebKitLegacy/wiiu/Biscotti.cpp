/*
 * Biscotti.h's View over WebProcess and WebPage.
 */

#include "WebKit.h"
#include "Biscotti.h"
#include "BiscottiInternal.h"
#include "BiscottiLog.h"
#include "BiscottiVersion.h"

#include "Bridge.h"
#include "AccountProfile.h"
#include "BridgeVersion.h"
#include "CompatLog.h"
#include "ConnectBinding.h"
#include "CommunityBinding.h"
#include "DiscoveryBinding.h"
#include "Wake.h"
#include "FieldTap.h"
#include "GamePadBinding.h"
#include "ICUData.h"
#include "JavaScriptZone.h"
#include "KeyboardEnter.h"
#include "LaunchBreakdown.h"
#include "LocalAccess.h"
#include "MemoryBreakdown.h"
#include "PassTiming.h"
#include "PlayerBinding.h"
#include "StartupFiles.h"
#include "StorageSave.h"
#include "TrustFolder.h"
#include "WebFrame.h"
#include "WebPage.h"
#include "WebProcess.h"
#include "WebStorageNamespaceProvider.h"
#include "AudioHandoff.h"
#include "Retry.h"
#include "audio/Output.h"
#include "FfmpegDemuxer.h"
#include <JavaScriptCore/CollectionScope.h>
#include <JavaScriptCore/HeapInlines.h>
#include <JavaScriptCore/HeapObserver.h>
#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSLock.h>
#include <JavaScriptCore/JSValueRef.h>
#include <JavaScriptCore/VMEntryScope.h>
#include <WebCore/BitmapTexture.h>
#include <WebCore/DOMWrapperWorld.h>
#include <WebCore/GraphicsLayerTextureMapper.h>
#include <WebCore/CommonVM.h>
#include <WebCore/CookieJar.h>
#include <WebCore/CookieJarDB.h>
#include <WebCore/CurlContext.h>
#include <WebCore/Document.h>
#include <WebCore/Editor.h>
#include <WebCore/Element.h>
#include <WebCore/ElementInlines.h>
#include <WebCore/FloatQuad.h>
#include <WebCore/FocusController.h>
#include <WebCore/FrameDestructionObserverInlines.h>
#include <WebCore/FrameInlines.h>
#include <WebCore/GCController.h>
#include <WebCore/GLESWiiU.h>
#include <WebCore/PaintWorkersWiiU.h>
#include <WebCore/HTMLFormElement.h>
#include <WebCore/HTMLInputElement.h>
#include <WebCore/HTMLNames.h>
#include <WebCore/HTMLParserIdioms.h>
#include <WebCore/HTMLTextAreaElement.h>
#include <WebCore/FrameTree.h>
#include <WebCore/HTMLTextFormControlElement.h>
#include <WebCore/ImageDecodeThreadWiiU.h>
#include <WebCore/ImageTraceWiiU.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/LocalFrameInlines.h>
#include <WebCore/LocalFrameView.h>
#include <WebCore/BackForwardCache.h>
#include <WebCore/MemoryCache.h>
#include <WebCore/MemoryRelease.h>
#include <WebCore/NetworkStorageSession.h>
#include <WebCore/NodeInlines.h>
#include <WebCore/PlatformKeyboardEvent.h>
#include <WebCore/PlatformMouseEvent.h>
#include <WebCore/JSDOMGlobalObject.h>
#include <WebCore/RenderBox.h>
#include <WebCore/RenderObjectInlines.h>
#include <WebCore/ResourceError.h>
#include <WebCore/ScriptController.h>
#include <WebCore/SecurityOrigin.h>
#include <WebCore/UserGestureIndicator.h>
#include <WebCore/Settings.h>
#include <WebCore/MediaElementPlayersWiiU.h>
#include <WebCore/MediaStartsWiiU.h>
#include <WebCore/SkinWiiU.h>
#include <WebCore/SocketSetupWiiU.h>
#include <WebCore/ThreadGlobalData.h>
#include <WebCore/UserAgent.h>
#include <WebCore/VideoHoleWiiU.h>
#include <WebCore/WindowsKeyboardCodes.h>
#include <algorithm>
#include <atomic>
#include <cairo.h>
#include <coreinit/core.h>
#include <coreinit/interrupts.h>
#include <coreinit/memory.h>
#include <coreinit/thread.h>
#include <wtf/wiiu/MemoryWatchdog.h>
#include <coreinit/time.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <fontconfig/fontconfig.h>
#include <malloc.h>
#include <mutex>
#include <pthread.h>
#include <nn/ac/ac_c.h>
#include <nn/act.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <sqlite3.h>
#include <wiiucompat.h>
#include <sys/stat.h>
#include <unicode/udata.h>
#include <wtf/Condition.h>
#include <wtf/DateMath.h>
#include <wtf/Lock.h>
#include <wtf/Threading.h>
#include <wtf/WallTime.h>
#include <wtf/text/WTFString.h>
#include <wtf/MonotonicTime.h>

namespace WTF {
// In ThreadingPOSIX.cpp.
void threadStopStatistics(unsigned& stops, uint64_t& longestTicks);
}

namespace Biscotti {

using namespace WebCore;

static String toString(const std::string& string)
{
    return String::fromUTF8(string.c_str());
}

static std::string toStdString(const String& string)
{
    auto utf8 = string.utf8();
    return std::string(utf8.data(), utf8.length());
}

// In the engine's FreeType, deps/freetype/ftsystem.c.
extern "C" void wiiu_ft_add_memory_file(const char* path, const void* data, unsigned long size);

// The console's fonts as the system hands them out, and the file each gets in the fonts folder.
// CafeStd has Latin, kana and 6,720 kanji but no Hangul and little simplified Chinese, and the other
// three fill that in.
struct SystemFont {
    OSSharedDataType type;
    const char* file;
};
constexpr SystemFont systemFonts[] = {
    { OS_SHAREDDATATYPE_FONT_STANDARD, "CafeStd.ttf" },
    { OS_SHAREDDATATYPE_FONT_CHINESE, "CafeCn.ttf" },
    { OS_SHAREDDATATYPE_FONT_KOREAN, "CafeKr.ttf" },
    { OS_SHAREDDATATYPE_FONT_TAIWANESE, "CafeTw.ttf" },
};

static std::string writeFontFile(const std::string& fontPath, const void* data, uint32_t size, bool stub)
{
    if (stub)
        return writeFontStub(fontPath) ? "stub written" : "can't write it";
    // The file system reads what it writes straight out of memory, so it gets a copy in the app's
    // heap rather than the system's shared font area.
    void* copy = memalign(64, size);
    if (!copy)
        return "no memory for a copy";
    memcpy(copy, data, size);
    FILE* file = fopen(fontPath.c_str(), "wb");
    if (!file) {
        free(copy);
        return "can't write it";
    }
    bool written = fwrite(copy, 1, size, file) == size;
    fclose(file);
    free(copy);
    return written ? std::to_string(size / 1024) + " KiB written" : "short write";
}

// WebKit only takes fonts through fontconfig, and the console's fonts are in memory. fontconfig
// finds fonts by listing a folder and cairo won't use one whose file isn't there, so each is written
// out to the data folder the first time. FreeType reads them from memory all the same, since from
// the SD card every glyph it loads costs a round trip to IOSU, so the file is a few bytes of stub
// unless WEBKIT_FONT_STUBS=0 asks for the full copy.
static std::string useSystemFont(const std::string& fontDirectory)
{
    const char* stubValue = getenv("WEBKIT_FONT_STUBS");
    const bool stub = !stubValue || strcmp(stubValue, "0");
    mkdir(fontDirectory.c_str(), 0777);
    std::string result;
    const void* standard = nullptr;
    uint32_t standardSize = 0;
    for (auto& font : systemFonts) {
        result += result.empty() ? "" : ", ";
        result += font.file;
        void* data = nullptr;
        uint32_t size = 0;
        if (!OSGetSharedData(font.type, 0, &data, &size) || !data || !size) {
            result += " not on the system";
            continue;
        }
        // Cemu hands out its one font for every type, and fontconfig dies on the copies. The
        // standard font comes first in systemFonts.
        if (font.type == OS_SHAREDDATATYPE_FONT_STANDARD) {
            standard = data;
            standardSize = size;
        } else if (standard && size == standardSize && (data == standard || !memcmp(data, standard, size))) {
            result += " is the standard font again";
            continue;
        }
        auto fontPath = fontDirectory + "/" + font.file;
        wiiu_ft_add_memory_file(fontPath.c_str(), data, size);
        // A file cut short by a run that didn't finish gets written again, and so does a full copy
        // when stubs are on, which gives the SD card its space back.
        bool there = fontFileCurrent(fontPath, stub, size);
        if (there)
            result += " already there";
        else {
            auto written = writeFontFile(fontPath, data, size, stub);
            there = written == "stub written" || written.find(" KiB written") != std::string::npos;
            result += " " + written;
        }
        // cairo checks the file every time it makes a face from it, and the answer is known now.
        if (there)
            wiiu_access_keep(fontPath.c_str(), R_OK, 0);
    }
    return result;
}

// Rules for which of the console's fonts a page gets. fontconfig has no config of its own here, so
// without them a page's sans-serif could come out in any of the four. CafeStd goes last on every
// pattern, so it's what a page gets for any family the console doesn't have. A page's lang puts the
// Korean or Chinese fonts ahead of it, and a character CafeStd lacks goes to whichever font has it.
static std::string fontRules(FcConfig* config)
{
    // Each font's family, in systemFonts' order, empty for one that isn't there.
    std::string families[std::size(systemFonts)];
    if (FcFontSet* fonts = FcConfigGetFonts(config, FcSetApplication)) {
        for (int index = 0; index < fonts->nfont; ++index) {
            FcChar8* file = nullptr;
            FcChar8* family = nullptr;
            if (FcPatternGetString(fonts->fonts[index], FC_FILE, 0, &file) != FcResultMatch
                || FcPatternGetString(fonts->fonts[index], FC_FAMILY, 0, &family) != FcResultMatch)
                continue;
            std::string path = reinterpret_cast<const char*>(file);
            for (size_t font = 0; font < std::size(systemFonts); ++font) {
                if (path.substr(path.rfind('/') + 1) == systemFonts[font].file)
                    families[font] = reinterpret_cast<const char*>(family);
            }
        }
    }

    std::string rules = "<?xml version=\"1.0\"?><fontconfig>";
    auto edit = [&](const char* file, const char* mode, const char* lang) {
        std::string family;
        for (size_t font = 0; font < std::size(systemFonts); ++font) {
            if (!strcmp(systemFonts[font].file, file))
                family = families[font];
        }
        if (family.empty())
            return;
        rules += "<match target=\"pattern\">";
        if (lang)
            rules += std::string("<test name=\"lang\" compare=\"contains\"><string>") + lang + "</string></test>";
        rules += std::string("<edit name=\"family\" mode=\"") + mode + "\"><string>" + family + "</string></edit></match>";
    };
    edit("CafeStd.ttf", "append_last", nullptr);
    // In this order, so the Taiwanese font ends up ahead of the Chinese one for Taiwan and Hong Kong.
    edit("CafeCn.ttf", "prepend_first", "zh");
    for (auto* lang : { "zh-tw", "zh-hk", "zh-mo" })
        edit("CafeTw.ttf", "prepend_first", lang);
    edit("CafeKr.ttf", "prepend_first", "ko");
    return rules + "</fontconfig>";
}

// fontconfig gets a config of just the font folder and those rules, made before WebKit starts, so it
// never goes looking for /etc/fonts.
static std::string setUpFontconfig(const std::string& fontDirectory)
{
    FcConfig* config = FcConfigCreate();
    FcConfigAppFontAddDir(config, reinterpret_cast<const FcChar8*>(fontDirectory.c_str()));
    auto rules = fontRules(config);
    bool loaded = FcConfigParseAndLoadFromMemory(config, reinterpret_cast<const FcChar8*>(rules.c_str()), FcTrue);
    FcConfigSetCurrent(config);
    FcFontSet* fonts = FcConfigGetFonts(config, FcSetApplication);
    return std::to_string(fonts ? fonts->nfont : 0) + " faces" + (loaded ? "" : ", its rules refused");
}

static double elapsedMs()
{
    return OSTicksToMicroseconds(OSGetSystemTime()) / 1000.0;
}

// ICU's data is one big-endian archive in the resource folder, and WebCore can't break lines
// without it. ICU keeps the pointer, so the copy lives as long as the app does. The read is the
// engine start's longest step on its own, so it can run on a thread while the steps that don't
// touch ICU go on (WEBKIT_ICU_PRELOAD=0 reads it in line).
static void* readICUOnThread(void* argument)
{
    readICUData(*static_cast<ICURead*>(argument), elapsedMs);
    return nullptr;
}

static std::string setICUData(ICURead& read, const char* how)
{
    if (!read.data)
        return read.error;
    UErrorCode error = U_ZERO_ERROR;
    installICUData(read.data, error);
    char text[96];
    snprintf(text, sizeof(text), "%ld KiB, %s, %s", read.size / 1024, u_errorName(error), how);
    return text;
}

static std::string loadICUData(const std::string& resourceDirectory)
{
    ICURead read;
    read.path = resourceDirectory + "/" U_ICUDATA_NAME ".dat";
    readICUData(read, elapsedMs);
    return setICUData(read, "read in line");
}

// wut starts the app's network connection with ACConnectAsync as the app starts and doesn't wait
// for it, so startup waits for it here before anything can go out.
static std::string connectNetwork()
{
    BOOL connected = FALSE;
    ACIsApplicationConnected(&connected);
    const char* how = connected ? "up already" : "connected";
    if (!connected) {
        NNResult result = ACConnect();
        if (NNResult_IsFailure(result)) {
            char text[48];
            snprintf(text, sizeof(text), "ACConnect failed with %08x", static_cast<unsigned>(result.value));
            return text;
        }
    }
    uint32_t address = 0;
    ACGetAssignedAddress(&address);
    char text[64];
    snprintf(text, sizeof(text), "%s, %u.%u.%u.%u", how, static_cast<unsigned>(address >> 24), static_cast<unsigned>((address >> 16) & 0xff),
        static_cast<unsigned>((address >> 8) & 0xff), static_cast<unsigned>(address & 0xff));
    return text;
}

// JavaScript's time zone, the offset the console's clock shows as GMT-05:00 for -300, so local
// times show what that clock does. ICU takes a GMT offset as a zone of its own, with no data for it.
// Writes the zone's name to zone and returns whether WebKit took it.
static bool setJavaScriptZone(int minutes, char (&zone)[16])
{
    snprintf(zone, sizeof(zone), "UTC");
    if (minutes)
        snprintf(zone, sizeof(zone), "GMT%c%02d:%02d", minutes < 0 ? '-' : '+', std::abs(minutes) / 60, std::abs(minutes) % 60);
    return WTF::setTimeZoneOverride(StringView::fromLatin1(zone));
}

// Whether startClock gave JavaScript a named zone, which keeps its rules when the clock moves.
static std::atomic<bool> javaScriptNamedZone;

// wiiu_clock_pick_zone's lookup: the id's offsets now and WIIU_ZONE_LATER_DAYS on.
static int lookupJavaScriptZone(const char* id, char* canonical, size_t size, int minutes[2])
{
    double now = ucal_getNow();
    return javaScriptZoneLookup(id, now, canonical, size, &minutes[0])
        && javaScriptZoneLookup(id, now + WIIU_ZONE_LATER_DAYS * 86400000.0, canonical, size, &minutes[1]);
}

// A Date: move changes the offset the clock shows by whole hours. Off Cocoa, every VM's date cache
// reads the override again on each entry, so pages see the new zone on their next call into JS. A
// named zone stays as it is.
static void clockMoved(int minutes)
{
    if (javaScriptNamedZone.load()) {
        OSReport("clock: UTC moved, JavaScript keeps its named time zone\n");
        return;
    }
    char zone[16];
    bool set = setJavaScriptZone(minutes, zone);
    OSReport("clock: JavaScript time zone now %s%s\n", zone, set ? "" : ", refused");
}

// The web profile in dataDirectory for the account signed in: AccountProfile.h's folder for its
// persistent id. With WEBKIT_ACCOUNT_PROFILES=0, and when the account service can't say,
// dataDirectory itself, which every account shares.
static std::string profileFolder(const std::string& dataDirectory, std::string& what)
{
    const char* on = getenv("WEBKIT_ACCOUNT_PROFILES");
    if (on && !strcmp(on, "0")) {
        what = "one for every account in " + dataDirectory + ", WEBKIT_ACCOUNT_PROFILES=0";
        return dataDirectory;
    }
    uint32_t id = 0;
    if (nn::act::Initialize().IsSuccess()) {
        id = nn::act::GetPersistentId();
        nn::act::Finalize();
    }
    return AccountProfile::prepare(dataDirectory, id, [&what](const std::string& line) { what = line; }, wiiu_files_fsync_here);
}

// The clock's offset from UTC, decided again now that env.txt is in, and JavaScript's time zone:
// the fixed offset, which follows the clock's later moves, or with WEBKIT_IANA_TIME_ZONE on a named
// zone from WEBKIT_TIME_ZONE or the console's account.
static std::string startClock()
{
    int minutes = 0;
    wiiu_clock_on_move(clockMoved);
    const char* source = wiiu_clock_start(&minutes);
    int clock[2] = { wiiu_clock_zone_minutes(), wiiu_clock_zone_minutes_later(WIIU_ZONE_LATER_DAYS) };
    char fixed[16];
    bool set = setJavaScriptZone(clock[0], fixed);
    char consoleZone[65];
    wiiu_clock_copy_zone(consoleZone, sizeof(consoleZone));
    char named[128];
    int zoneMinutes[2] = { 0, 0 };
    int picked = wiiu_clock_pick_zone(getenv("WEBKIT_IANA_TIME_ZONE"), getenv("WEBKIT_TIME_ZONE"), source, consoleZone,
        clock, lookupJavaScriptZone, named, sizeof(named), zoneMinutes);
    const char* how = "fixed offset";
    if (picked == WIIU_ZONE_OVERRIDE || picked == WIIU_ZONE_CONSOLE) {
        if (WTF::setTimeZoneOverride(StringView::fromLatin1(named))) {
            javaScriptNamedZone.store(true);
            how = picked == WIIU_ZONE_OVERRIDE ? "WEBKIT_TIME_ZONE" : "console zone";
        } else
            how = "fixed offset, named zone refused";
    } else if (picked == WIIU_ZONE_REFUSED)
        how = "fixed offset, WEBKIT_TIME_ZONE refused";
    else if (picked == WIIU_ZONE_ENV_OFFSET)
        how = "fixed offset, WEBKIT_UTC_OFFSET_MIN set";
    else if (picked == WIIU_ZONE_NO_ID)
        how = "fixed offset, no console zone ICU knows";
    else if (picked == WIIU_ZONE_DISAGREES) {
        OSReport("clock: console zone %s is %d and %d min in ICU, clock %d and %d, JavaScript keeps the fixed offset\n",
            named, zoneMinutes[0], zoneMinutes[1], clock[0], clock[1]);
        how = "fixed offset, console zone disagrees";
    }
    bool isNamed = javaScriptNamedZone.load();
    char line[224];
    snprintf(line, sizeof(line), "UTC offset %d min from %s, JavaScript time zone %s%s (%s)", minutes, source,
        isNamed ? named : fixed, isNamed || set ? "" : " refused", how);
    return line;
}

// initialize's steps and when it began and ended, for the `launch:` lines.
static LaunchBreakdown launchSteps;
static double initializeBeganMs;
static double initializeEndedMs;
static bool firstPageLogged;

// The first main frame load to finish, from WebPage. One line, with how long after the engine start.
void launchFirstPageLoaded()
{
    if (firstPageLogged || !initializeEndedMs)
        return;
    firstPageLogged = true;
    char line[160];
    formatFirstPageLine(line, sizeof(line), initializeBeganMs, initializeEndedMs, elapsedMs());
    OSReport("%s\n", line);
}

// initialize's log, which shutdown tells about its steps too.
static std::function<void(const std::string&)> appLog;

// The app's network link after startup, checked when a page load or media request fails. Each
// change goes to the app's log as "network: link down, ..." or "network: link up, <address>".
static std::mutex linkLock;
// Under linkLock: the last check found the link down, and when the last connect that doesn't wait
// went out.
static bool linkWasDown;
static double lastConnectAsyncMs = -1e9;
// A media thread's ACConnect is waiting for the link.
static std::atomic<bool> linkConnecting;
// WEBKIT_LINK_CHECK=0 leaves the link alone after startup, and linkUp() says it's up.
static bool linkCheckOn = true;
// The least time between connects that don't wait, so a page that fails over and over doesn't ask
// for one each time.
constexpr double kConnectAsyncGapMs = 10000;

static void logNetwork(const char* format, ...) __attribute__((format(printf, 1, 2)));
static void logNetwork(const char* format, ...)
{
    char line[96];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    if (appLog)
        appLog(line);
    else
        OSReport("engine: %s\n", line);
}

// The console's IPv4 address as dotted text for window.wiiu.app.address, "" while the link is down.
static std::string consoleAddress()
{
    BOOL connected = FALSE;
    uint32_t address = 0;
    if (NNResult_IsFailure(ACIsApplicationConnected(&connected)) || !connected || NNResult_IsFailure(ACGetAssignedAddress(&address)) || !address)
        return { };
    char text[16];
    snprintf(text, sizeof(text), "%u.%u.%u.%u", static_cast<unsigned>(address >> 24), static_cast<unsigned>((address >> 16) & 0xff),
        static_cast<unsigned>((address >> 8) & 0xff), static_cast<unsigned>(address & 0xff));
    return text;
}

static void logLinkUp()
{
    uint32_t address = 0;
    ACGetAssignedAddress(&address);
    logNetwork("network: link up, %u.%u.%u.%u", static_cast<unsigned>(address >> 24), static_cast<unsigned>((address >> 16) & 0xff),
        static_cast<unsigned>((address >> 8) & 0xff), static_cast<unsigned>(address & 0xff));
}

// The media layer's check, on a stream's or file's thread: with the link down, one ACConnect, which
// waits while the console connects. Back when the link was down and is up now.
static Media::Link checkLinkWaiting()
{
    std::lock_guard<std::mutex> locker(linkLock);
    BOOL connected = FALSE;
    ACIsApplicationConnected(&connected);
    if (connected) {
        if (!std::exchange(linkWasDown, false))
            return Media::Link::Up;
        logLinkUp();
        return Media::Link::Back;
    }
    linkWasDown = true;
    logNetwork("network: link down, connecting for a media request");
    linkConnecting = true;
    NNResult result = ACConnect();
    linkConnecting = false;
    if (NNResult_IsFailure(result)) {
        logNetwork("network: link down, ACConnect failed with %08x", static_cast<unsigned>(result.value));
        return Media::Link::Down;
    }
    linkWasDown = false;
    logLinkUp();
    return Media::Link::Back;
}

bool linkUp()
{
    if (!linkCheckOn)
        return true;
    if (linkConnecting)
        return false;
    std::lock_guard<std::mutex> locker(linkLock);
    BOOL connected = FALSE;
    ACIsApplicationConnected(&connected);
    if (connected) {
        if (std::exchange(linkWasDown, false))
            logLinkUp();
        return true;
    }
    linkWasDown = true;
    double now = elapsedMs();
    if (now - lastConnectAsyncMs < kConnectAsyncGapMs)
        return false;
    lastConnectAsyncMs = now;
    NNResult result = ACConnectAsync();
    if (NNResult_IsFailure(result))
        logNetwork("network: link down, ACConnectAsync failed with %08x", static_cast<unsigned>(result.value));
    else
        logNetwork("network: link down, connecting");
    return false;
}

// The watchdog's releases, on the engine thread between frames. Soft is WebCore's pressure release
// without its critical part (dead resources, font, style and glyph caches), decoded images not
// painted in the last second, and a full collection. Hard is the critical release: the back/forward
// cache, every live resource's decoded data, all compiled code and a synchronous full collection.
// Deleting code with JavaScript on the stack would return into freed code, so then hard does soft.
// A guard stop asked for a termination, which the script takes at its next trap check. One the
// script never got to would end the next script that starts, so the hard release clears it.
static std::atomic<bool> guardStopped;
// The global object of the script the guard stopped, kept as an address to compare with each page's
// frames. Nothing reads through it, since that script's page can be gone by then.
static std::atomic<const void*> guardStoppedGlobal;

static void releaseAtLevel(MemoryLevel level)
{
    if (level == MemoryLevel::Hard && !commonVM().isEntered()) {
        if (guardStopped.exchange(false)) {
            commonVM().traps().clearTrap(JSC::VMTraps::NeedTermination);
            commonVM().clearHasTerminationRequest();
        }
        WebCore::releaseMemory(Critical::Yes, Synchronous::Yes);
        return;
    }
    WebCore::releaseMemory(Critical::No, Synchronous::Yes);
    MemoryCache::singleton().pruneLiveResourcesToSize(0);
    GCController::singleton().garbageCollectNow();
}

static void releaseForWatchdog(MemoryLevel level)
{
    // The line walks the memory cache and allocates, so a hard release, which a guard stop can run with
    // malloc nearly out, gets only the one after it.
    if (level == MemoryLevel::Soft)
        memoryBreakdownLog(BreakdownWhy::BeforeRelease);
    releaseAtLevel(level);
    memoryBreakdownLog(BreakdownWhy::AfterRelease);
}

// The guard's stop, from its thread. Only while script runs, so no request waits for a later one.
static void stopForGuard()
{
    guardStopped = true;
    if (auto* vm = commonVMOrNull(); vm && vm->isEntered()) {
        if (auto* scope = vm->entryScope)
            guardStoppedGlobal = scope->globalObject();
        vm->notifyNeedTermination();
    }
}

// Gives the watchdog the JS heap's size after each collection, and when each started and ended for
// the `gc:` line. Added once the VM exists.
class WatchdogHeapObserver final : public JSC::HeapObserver {
public:
    void willGarbageCollect() override { memoryWatchdogCollectionStarted(commonVM().heap.size()); }
    void didGarbageCollect(JSC::CollectionScope scope) override
    {
        auto& heap = commonVM().heap;
        bool full = scope == JSC::CollectionScope::Full;
        size_t after = full ? heap.sizeAfterLastFullCollection() : heap.sizeAfterLastEdenCollection();
        memoryWatchdogCollected(after);
        memoryWatchdogCollectionEnded(full, after);
    }
};

static void watchHeap()
{
    static bool watching;
    if (watching || !commonVMOrNull())
        return;
    static WatchdogHeapObserver observer;
    JSC::JSLockHolder lock(commonVM());
    commonVM().heap.addObserver(&observer);
    watching = true;
}

// Malloc hands out 16 KiB aligned blocks, which is what the JS heap is made of, from 1 MiB slabs
// unless WEBKIT_BLOCK_POOL is 0. Runs before the engine's first aligned block; blocks taken earlier
// aren't pooled, and free() leaves them to dlmalloc.
static void applyBlockPool()
{
    const char* pool = getenv("WEBKIT_BLOCK_POOL");
    bool on = !(pool && pool[0] == '0' && !pool[1]);
    wiiu_malloc_block_pool(on);
    OSReport("memory: block pool %s\n", on ? "on (WEBKIT_BLOCK_POOL=0 turns it off)" : "off");
}

// JavaScriptCore lets its heap grow by a share of itself before the next collection: twice under a
// quarter of the RAM it plans for, 1.5 times under half, 1.24 times past that. Planning for all of
// MEM2, a 144 MiB heap takes another 144 MiB before it collects. WEBKIT_JS_RAM_MIB (256 unless set,
// 0 for all of MEM2) is the RAM it plans for instead. An app that set JSC_forceRAMSize keeps its own.
static void planJavaScriptHeap()
{
    unsigned mib = 256;
    if (const char* text = getenv("WEBKIT_JS_RAM_MIB"); text && *text) {
        char* end = nullptr;
        unsigned long value = strtoul(text, &end, 10);
        if (!*end && value < 2048)
            mib = value;
    }
    if (!mib) {
        OSReport("memory: JavaScript collections planned for all of MEM2 (WEBKIT_JS_RAM_MIB=0)\n");
        return;
    }
    char bytes[16];
    snprintf(bytes, sizeof(bytes), "%u", mib * 1024 * 1024);
    if (setenv("JSC_forceRAMSize", bytes, 0) || strcmp(getenv("JSC_forceRAMSize"), bytes)) {
        OSReport("memory: JavaScript collections planned for the app's JSC_forceRAMSize\n");
        return;
    }
    OSReport("memory: JavaScript collections planned for %u MiB, every 24 percent of growth past a %u MiB heap, WEBKIT_JS_RAM_MIB=0 for all of MEM2\n",
        mib, mib / 2);
}

// JavaScriptCore's language features that are compiled in but off by its own default. Iterator.concat
// is on unless env.txt says JSC_useIteratorSequencing=0. Temporal (JSC_useTemporal=1) and the
// DisposableStack builtins (JSC_useExplicitResourceManagement=1) stay off unless env.txt turns them
// on: Temporal's time zones come from ICU 70 data. This JSC's parser has no using syntax at all.
static void planJavaScriptFeatures()
{
    setenv("JSC_useIteratorSequencing", "1", 0);
    auto on = [](const char* name) {
        const char* value = getenv(name);
        return value && (!strcmp(value, "1") || !strcmp(value, "true"));
    };
    OSReport("js: Iterator.concat %s, Temporal %s, DisposableStack %s\n",
        on("JSC_useIteratorSequencing") ? "on" : "off (JSC_useIteratorSequencing=0)",
        on("JSC_useTemporal") ? "on (JSC_useTemporal=1)" : "off",
        on("JSC_useExplicitResourceManagement") ? "on (JSC_useExplicitResourceManagement=1)" : "off");
}

// compat.log, in the app's folder: the ring from CompatLog.h, saved whole through the SD writer.
// COMPAT_LOG=1 in env.txt turns it on; it is off when unset. A save follows the first entry and
// then at most one every 5 s, plus one when a View goes, so up to 5 s of entries can wait for the
// next error or the next View close. Engine thread only.
struct CompatSink {
    static constexpr uint64_t kSaveIntervalMs = 5000;

    static CompatSink& get()
    {
        static CompatSink sink;
        return sink;
    }

    bool enabled() const { return m_enabled; }

    // The line the start-up log gives.
    std::string describe()
    {
        const char* value = getenv("COMPAT_LOG");
        if (!value || strcmp(value, "1"))
            return "off (COMPAT_LOG=1 turns it on)";
        const char* directory = wiiu_diag_directory();
        if (!directory || !*directory)
            return "off, the app has no log folder";
        m_path = std::string(directory) + "/compat.log";
        m_enabled = true;
        return "on, " + m_path + ", " + std::to_string(Biscotti::CompatLog::kMaxEntries) + " entries at most";
    }

    void note(const String& pageURL, int level, const String& message)
    {
        if (!m_enabled)
            return;
        bool isError = level == static_cast<int>(JSC::MessageLevel::Error);
        if (!isError || !m_ring.note(toStdString(pageURL), true, toStdString(message)))
            return;
        m_dirty = true;
        uint64_t now = wiiu_diag_ms();
        if (!m_saved || now - m_lastSave >= kSaveIntervalMs)
            flush();
    }

    void flush()
    {
        if (!m_enabled || !m_dirty)
            return;
        std::string text = m_ring.render();
        wiiu_writer_save(m_path.c_str(), text.data(), text.size());
        m_dirty = false;
        m_saved = true;
        m_lastSave = wiiu_diag_ms();
    }

private:
    Biscotti::CompatLog::Ring m_ring;
    std::string m_path;
    bool m_enabled { false };
    bool m_dirty { false };
    bool m_saved { false };
    uint64_t m_lastSave { 0 };
};

int version()
{
    return BISCOTTI_VERSION;
}

const char* versionString()
{
    return BISCOTTI_VERSION_STRING;
}

static bool addTrustRootsFile(const std::string& path, std::string& what);

void initialize(const std::string& dataDirectory, const std::string& resourceDirectory, const std::function<void(const std::string&)>& log)
{
    appLog = log;
    initializeBeganMs = elapsedMs();
    applyBlockPool();

    // Which engine and bridge this is, first, so every log says what it ran.
    OSReport("biscotti: %s, window.wiiu %d.%d.%d\n", BISCOTTI_VERSION_STRING, kBridgeMajor, kBridgeMinor, kBridgePatch);

    // Says when each step starts, so a hang shows where, and then what it came to.
    auto step = [&](const char* name, const std::function<std::string()>& work) {
        if (log)
            log(std::string(name) + "...");
        double start = elapsedMs();
        std::string result = work();
        launchSteps.add(name, elapsedMs() - start);
        if (log) {
            char line[160];
            snprintf(line, sizeof(line), "%s: %s%s%.0f ms", name, result.c_str(), result.empty() ? "" : ", ", elapsedMs() - start);
            log(line);
        }
    };

    // One GC marker: more would be helper threads that can run on any core and mark next to the
    // collector with GCC's atomics, which Espresso gets wrong across cores. JavaScriptCore reads this
    // when it starts, and an app that set it first keeps its own. It turns its concurrent collector
    // off on PowerPC by itself.
    setenv("JSC_numberOfGCMarkers", "1", 0);
    planJavaScriptHeap();
    planJavaScriptFeatures();

    // compat.log, once env.txt is in.
    step("compat log", [] { return CompatSink::get().describe(); });

    // The thread placement table, once env.txt is in, before WebKit starts any of its threads.
    wiiu_threads_report();

    // The SD card writer on core 2, after the app has read env.txt, which can turn it off with
    // WIIU_SD_WRITER=0. From here on this thread's fsyncs, SQLite's among them, are the writer's,
    // which gives up SQLite's order between its journal and the database until the next pass.
    // WIIU_DEFER_SYNCS=0 keeps them on this thread.
    step("SD card writer", [] {
        wiiu_writer_start();
        const char* defer = getenv("WIIU_DEFER_SYNCS");
        if (defer && (!strcmp(defer, "0") || !strcmp(defer, "off")))
            return std::string("the engine's fsyncs stay on the engine thread (WIIU_DEFER_SYNCS=0)");
        wiiu_files_defer_syncs();
        return std::string("the engine's fsyncs go to the writer");
    });

    // wut can't lock files, and nothing but this app opens its databases, so SQLite gets the VFS
    // that never asks for a lock.
    step("SQLite", [] {
        return std::string(sqlite3_vfs_register(sqlite3_vfs_find("unix-none"), 1) == SQLITE_OK ? "" : "no unix-none VFS");
    });

    mkdir(dataDirectory.c_str(), 0777);
    auto fontDirectory = dataDirectory + "/fonts";
    std::string profileDirectory;
    step("profile", [&] {
        std::string what;
        profileDirectory = profileFolder(dataDirectory, what);
        return what;
    });
    // The ICU read starts here and is waited for before the first step that can use ICU: the clock's
    // zone goes through WTF, and WebKit's start uses ICU for everything.
    const char* preloadValue = getenv("WEBKIT_ICU_PRELOAD");
    const bool preload = !preloadValue || strcmp(preloadValue, "0");
    ICURead icuRead;
    icuRead.path = resourceDirectory + "/" U_ICUDATA_NAME ".dat";
    pthread_t icuThread;
    bool icuThreadStarted = false;
    if (preload) {
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, 64 * 1024);
        icuThreadStarted = !pthread_create(&icuThread, &attributes, readICUOnThread, &icuRead);
        pthread_attr_destroy(&attributes);
    }
    if (!icuThreadStarted)
        step("ICU data", [&] { return loadICUData(resourceDirectory); });
    step("font file", [&] { return useSystemFont(fontDirectory); });
    step("fontconfig", [&] { return setUpFontconfig(fontDirectory); });
    step("network", [] { return connectNetwork(); });
    if (const char* check = getenv("WEBKIT_LINK_CHECK"); check && !strcmp(check, "0")) {
        linkCheckOn = false;
        OSReport("engine: network link check off, WEBKIT_LINK_CHECK=0\n");
    } else
        Media::setLinkCheck(checkLinkWaiting);
    if (icuThreadStarted) {
        step("ICU data", [&] {
            double waited = elapsedMs();
            pthread_join(icuThread, nullptr);
            char how[48];
            snprintf(how, sizeof(how), "read on a thread in %.0f ms, waited %.0f", icuRead.readMs, elapsedMs() - waited);
            return setICUData(icuRead, how);
        });
    }
    step("clock", [] { return startClock(); });
    // Playback goes out through AX, at 48 kHz like the streams it plays, and until an app starts
    // AX the system keeps playing the launch music on the GamePad. The audio layer owns AX, and the
    // engine thread's core becomes AX's.
    step("audio", [] {
        Media::Audio::Output::start("the engine");
        return std::string();
    });
    step("WebKit", [&] {
        WebKit::WebProcess::singleton().initialize(toString(profileDirectory), toString(resourceDirectory), toString(dataDirectory));
        return std::string();
    });
    // BISCOTTI_TRUST_DIR=0 leaves the folder alone. A bad file is skipped with one line.
    step("trust", [&] {
        auto* off = getenv("BISCOTTI_TRUST_DIR");
        if (off && !strcmp(off, "0"))
            return std::string("off, BISCOTTI_TRUST_DIR=0");
        auto folder = dataDirectory + "/trust";
        auto result = TrustFolder::loadAll(folder, addTrustRootsFile, [&](const std::string& line) {
            OSReport("%s\n", line.c_str());
        });
        if (!result.folder)
            return "no " + folder;
        return std::to_string(result.added) + " of " + std::to_string(result.tried) + " files in " + folder;
    });
    // A `memory:` line every 10 s from a thread on core 2; releases only with WEBKIT_MEMORY_PRESSURE=1.
    // The guard stops a script before malloc runs out.
    memoryGuardSetStop(stopForGuard);
    memoryWatchdogStart(releaseForWatchdog);
    memoryBreakdownStart();
    OSReport("engine: image decode thread %s\n", WebCore::ImageDecodeThread::describe());
    OSReport("engine: image trace %s\n", WebCore::ImageTrace::describe());
    char launch[320];
    launchSteps.format(launch, sizeof(launch));
    OSReport("%s\n", launch);
    initializeEndedMs = elapsedMs();
    storageSaveRequests().attach();
}

bool startCompositing(const GPU& gpu)
{
    WebCore::GLESWiiU::GPU layerGPU;
    layerGPU.lock = gpu.lock;
    layerGPU.unlock = gpu.unlock;
    layerGPU.available = gpu.available;
    layerGPU.context = gpu.context;
    switch (WebCore::BitmapTexture::paintSplit()) {
    case WebCore::BitmapTexture::PaintSplit::Off:
        OSReport("engine: paint split off\n");
        break;
    case WebCore::BitmapTexture::PaintSplit::Timed:
        OSReport("engine: paint split on, WEBKIT_PAINT_SPLIT=1 times each tile's paint in parts\n");
        break;
    case WebCore::BitmapTexture::PaintSplit::Recorded:
        OSReport("engine: paint split on, WEBKIT_PAINT_SPLIT=record records each tile's paint and replays it\n");
        break;
    }
    OSReport("engine: paint in place %s, visible tiles first %s\n", WebCore::BitmapTexture::paintInPlace() ? "on" : "off (WEBKIT_PAINT_IN_PLACE=0)",
        WebCore::GraphicsLayerTextureMapper::paintVisibleFirst() ? "on" : "off (WEBKIT_PAINT_VISIBLE_FIRST=0)");
    WebCore::PaintWorkers::setHealthReader([] {
        WebCore::PaintWorkers::Health health;
        health.playing = playerHealth.playing.load(std::memory_order_relaxed);
        health.hasAudio = playerHealth.hasAudio.load(std::memory_order_relaxed);
        health.hasVideo = playerHealth.hasVideo.load(std::memory_order_relaxed);
        health.audioQueued = playerHealth.audioQueued.load(std::memory_order_relaxed);
        health.audioLow = playerHealth.audioLow.load(std::memory_order_relaxed);
        health.picturesReady = playerHealth.picturesReady.load(std::memory_order_relaxed);
        health.underruns = playerHealth.underruns.load(std::memory_order_relaxed);
        health.drops = playerHealth.drops.load(std::memory_order_relaxed);
        health.softwareVideo = playerHealth.softwareVideo.load(std::memory_order_relaxed);
        return health;
    });
    if (!WebCore::GLESWiiU::initialize(layerGPU))
        return false;
    WebCore::PaintWorkers::start();
    return true;
}

void stopCompositing()
{
    WebCore::PaintWorkers::stop();
    WebCore::GLESWiiU::shutdown();
}

std::string takePaintThreadsLine()
{
    return WebCore::PaintWorkers::takeLine();
}

CompositingMemory compositingMemory()
{
    auto counts = WebCore::GLESWiiU::counts();
    return { counts.memory, counts.peakMemory };
}

static std::vector<std::string>& hostsMapped()
{
    static auto* hosts = new std::vector<std::string>;
    return *hosts;
}

// The address each mapped host got; curl takes the first CONNECT_TO match, so a later one never applies.
static std::vector<std::pair<std::string, std::string>>& addressesMapped()
{
    static auto* addresses = new std::vector<std::pair<std::string, std::string>>;
    return *addresses;
}

const std::vector<std::string>& mappedHosts()
{
    return hostsMapped();
}

static void withholdCookiesFrom(const std::string& host)
{
    auto name = toString(host);
    if (!WebCore::CurlContext::singleton().withholdsCookiesFrom(name))
        WebCore::CurlContext::singleton().withholdCookiesFrom(name);
}

void mapHost(const std::string& host, const std::string& address, bool sendCookies)
{
    if (host.empty() || address.empty() || host.find(':') != std::string::npos || address.find(':') != std::string::npos) {
        OSReport("mapHost: refused \"%s\" to \"%s\", empty or has a colon\n", host.c_str(), address.c_str());
        return;
    }
    auto& addresses = addressesMapped();
    for (auto& mapped : addresses) {
        if (mapped.first != host)
            continue;
        if (mapped.second != address)
            OSReport("mapHost: %s is already mapped to %s, refused %s\n", host.c_str(), mapped.second.c_str(), address.c_str());
        else if (!sendCookies)
            withholdCookiesFrom(host);
        return;
    }
    addresses.emplace_back(host, address);
    auto entry = host + "::" + address + ":";
    WebCore::CurlContext::singleton().addConnectTo(entry.c_str());
    if (!sendCookies)
        withholdCookiesFrom(host);
    hostsMapped().push_back(host);
}

static bool readWholeFile(const std::string& path, std::string& contents)
{
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return false;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    contents.assign(size > 0 ? size : 0, '\0');
    bool read = size >= 0 && fread(contents.data(), 1, contents.size(), file) == contents.size();
    fclose(file);
    return read;
}

std::string trustRootsFile()
{
    if (auto* path = std::get_if<String>(&WebCore::CurlContext::singleton().sslHandle().getCACertInfo()))
        return toStdString(*path);
    return { };
}

static bool addTrustRootsFile(const std::string& path, std::string& what)
{
    static auto* bundle = new TrustFolder::Bundle;

    if (bundle->has(path)) {
        what = path + " is already added";
        return true;
    }

    std::string added;
    if (!readWholeFile(path, added)) {
        what = "can't read " + path;
        return false;
    }
    size_t count = 0;
    for (size_t at = added.find("-----BEGIN CERTIFICATE-----"); at != std::string::npos; at = added.find("-----BEGIN CERTIFICATE-----", at + 1))
        count++;
    if (!count) {
        what = "no certificates in " + path;
        return false;
    }
    // Each one has to parse, since curl turns down a file with a bad one and every HTTPS load
    // with it.
    size_t parsed = 0;
    if (auto* bio = BIO_new_mem_buf(added.data(), static_cast<int>(added.size()))) {
        while (auto* certificate = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr)) {
            X509_free(certificate);
            ++parsed;
        }
        BIO_free(bio);
    }
    ERR_clear_error();
    if (parsed != count) {
        what = std::to_string(count - parsed) + " of the " + std::to_string(count) + " certificates in " + path + " don't parse";
        return false;
    }
    if (bundle->roots.empty()) {
        auto engineRoots = trustRootsFile();
        if (!readWholeFile(engineRoots, bundle->roots)) {
            what = "can't read the engine's roots in " + engineRoots;
            return false;
        }
    }
    auto combined = toStdString(WebKit::WebProcess::singleton().dataDirectory()) + "/trust-roots.crt";
    bool same = false;
    // Curl reads it at the next connection, so it's saved here and now, through a .new file.
    bool saved = bundle->add(path, added, [&](const std::string& roots) {
        std::string before;
        wiiu_recover_file(combined.c_str());
        same = readWholeFile(combined, before) && before == roots;
        return same || !wiiu_save_file(combined.c_str(), roots.data(), roots.size());
    });
    if (!saved) {
        what = "can't write " + combined;
        return false;
    }
    WebCore::CurlContext::singleton().sslHandle().setCACertPath(toString(combined));
    what = std::to_string(count) + (count == 1 ? " root from " : " roots from ") + path + ", with the engine's in " + combined
        + (same ? "" : ", written");
    return true;
}

std::string addTrustRoots(const std::string& path)
{
    std::string what;
    addTrustRootsFile(path, what);
    return what;
}

std::string defaultUserAgent()
{
    return toStdString(WebCore::standardUserAgent());
}

std::string setAdFilterList(const std::string& path)
{
    return toStdString(WebKit::WebProcess::singleton().setAdFilterList(toString(path)));
}

void setAdFilterListInBackground(const std::string& path, std::function<void(const std::string&)> done)
{
    WebKit::WebProcess::singleton().setAdFilterListInBackground(toString(path), [done = WTFMove(done)](const String& what) {
        if (done)
            done(toStdString(what));
    });
}

void setDiskCacheSize(uint64_t bytes)
{
    WebKit::WebProcess::singleton().setDiskCacheSize(static_cast<int64_t>(std::min<uint64_t>(bytes, INT64_MAX)));
}

bool cookiesKeptOnDisk()
{
    auto* session = WebKit::WebProcess::singleton().storageSession(PAL::SessionID::defaultSessionID());
    return session && session->cookieDatabase().keepsCookiesOnDisk();
}

void reopenCookieJar(const std::string& path)
{
    if (auto* session = WebKit::WebProcess::singleton().storageSession(PAL::SessionID::defaultSessionID()))
        session->setCookieDatabase(makeUniqueRef<WebCore::CookieJarDB>(toString(path)));
}

std::string saveStorage()
{
    double start = elapsedMs();
    std::string cookies = "no cookie jar";
    if (auto* session = WebKit::WebProcess::singleton().storageSession(PAL::SessionID::defaultSessionID())) {
        int count = session->cookieDatabase().saveNow();
        cookies = count < 0 ? "no cookie changes to save" : "cookie jar save of " + std::to_string(count) + " cookies queued";
    }
    WebKit::WebStorageNamespaceProvider::syncLocalStorage();
    char took[48];
    snprintf(took, sizeof(took), " in %.0f ms", elapsedMs() - start);
    return cookies + ", local storage changes handed to its thread" + took;
}

void iterate()
{
    static const bool timing = getenv("WEBKIT_LOAD_TIMING");
    static PassTiming passes;
    if (timing)
        passes.begin(elapsedMs());
    // A HOME release asked for the stores' saves, ahead of anything else due.
    storageSaveRequests().serve([] { return saveStorage(); });
    WebKit::WebProcess::singleton().iterate();
    watchHeap();
    memoryWatchdogService();
    memoryBreakdownService();
    if (!timing)
        return;
    double now = elapsedMs();
    passes.end(now);
    PassTiming::Report report;
    if (passes.take(now, 10000, report)) {
        OSReport("engine: passes: %u in %.1f s, busy %.0f%%, longest %.0f ms, %u over 250 ms, %u over 1 s, longest away %.0f ms\n",
            report.passes, report.spanMs / 1000, report.busyMs * 100 / report.spanMs, report.longestPassMs, report.over250,
            report.overSecond, report.longestGapMs);
    }
}

void releaseCachedPages()
{
    auto& pages = BackForwardCache::singleton();
    auto& resources = MemoryCache::singleton();
    auto before = resources.getStatistics();
    unsigned held = pages.pageCount();
    unsigned liveKiB = 0, deadKiB = 0;
    for (auto* each : { &before.images, &before.cssStyleSheets, &before.scripts, &before.xslStyleSheets, &before.fonts }) {
        liveKiB += each->liveSize / 1024;
        deadKiB += (each->size - each->liveSize) / 1024;
    }
    pages.pruneToSizeNow(0, PruningReason::MemoryPressure);
    releaseAtLevel(MemoryLevel::Soft);
    OSReport("memory: dropped %u cached pages of %u, memory cache %u KiB live and %u KiB dead before, %u KiB after\n",
        held - pages.pageCount(), held, liveKiB, deadKiB, resources.size() / 1024);
}

void setMemoryExhaustedHandler(void (*handler)())
{
    memoryWatchdogSetExhaustedHandler(handler);
}

std::string setFormControlSkin(const std::string& path)
{
    auto& skin = WebCore::SkinWiiU::singleton();
    if (path.empty()) {
        skin.clear();
        return "off";
    }
    auto data = WTF::FileSystemImpl::readEntireFile(toString(path));
    if (!data)
        return "can't read " + path;
    unsigned images = skin.load(data->span());
    return images ? std::to_string(images) + " images" : "not a skin file";
}

std::string setFormControlSkin(const std::vector<uint8_t>& bytes)
{
    auto& skin = WebCore::SkinWiiU::singleton();
    if (bytes.empty()) {
        skin.clear();
        return "off";
    }
    unsigned images = skin.load(std::span<const uint8_t>(bytes.data(), bytes.size()));
    return images ? std::to_string(images) + " images" : "not a skin file";
}

void setUserStyleSheet(const std::string& url)
{
    WebKit::WebProcess::singleton().setUserStyleSheet(toString(url));
}

// The playbackRates the element players play, from setElementPlayers. Both 0 without players or
// for players that play every rate at 1.
static double elementSlowestRate;
static double elementFastestRate;

void setElementPlayers(std::function<std::unique_ptr<Media::ElementPlayer>(bool video)> factory, double slowestRate, double fastestRate)
{
    bool rates = factory && slowestRate > 0 && fastestRate > slowestRate;
    elementSlowestRate = rates ? slowestRate : 0;
    elementFastestRate = rates ? fastestRate : 0;
    static const bool documents = [] {
        const char* value = getenv("WEBKIT_MEDIA_DOCUMENTS");
        bool on = !value || strcmp(value, "0");
        OSReport("media: a bare video or sound file %s\n", on ? "opens as a page, WEBKIT_MEDIA_DOCUMENTS=0 to turn it off" : "goes to the download question (WEBKIT_MEDIA_DOCUMENTS=0)");
        return on;
    }();
    WebKit::WebProcess::singleton().setMediaDocuments(documents && factory);
    WebCore::setMediaElementPlayers(WTFMove(factory));
}

bool trustLocalFolder(const std::string& folder)
{
    return LocalAccess::trust(folder);
}

void setMediaNeedsGesture(bool need)
{
    WebCore::MediaStartsWiiU::setNeedGesture(need);
}

void setMediaInputWindow(double seconds)
{
    WebCore::MediaStartsWiiU::setInputWindow(seconds);
}

void shutdown()
{
    // Says when each step starts, so a hang shows where, and how long it took.
    auto step = [](const char* doing, const char* done, const std::function<void()>& work) {
        if (appLog)
            appLog(std::string(doing) + "...");
        double start = elapsedMs();
        work();
        if (appLog) {
            char line[160];
            snprintf(line, sizeof(line), "%s in %.0f ms", done, elapsedMs() - start);
            appLog(line);
        }
    };

    // The exit saves the stores itself, so a release from here on doesn't wait for the engine thread.
    storageSaveRequests().detach();
    // A bad free from here on is logged and leaked rather than taking the console down.
    wiiu_malloc_exiting();
    memoryWatchdogStop();
    // Before WebCore goes, since a decode that finishes hands its frame back to the engine thread.
    step("stopping the image decode thread", "image decode thread stopped", [] { WebCore::ImageDecodeThread::stop(); });
    WebKit::WebProcess::singleton().terminate(step);
    // With curl's thread stopped and the player gone, every socket should be closed. The socket
    // library's shutdown after main waits on any that aren't, and the app doesn't unload.
    OSReport("sockets: %d open after the engine's network stopped\n", SocketSetup::openCount().load());
    // The engine's thread is WebCore's main thread, and here it ends before the app does. Its
    // per-thread data goes when it exits, and without destroy() first the fonts' destructors ask
    // for that data and build it again halfway through. WebCore's worker threads do the same.
    step("destroying the engine thread's WebCore data", "WebCore data destroyed", [] { WebCore::threadGlobalData().destroy(); });
    step("closing a parked audio output", "parked audio output closed", [] { Media::AudioHandoff::shared().closeAll(); });
    step("stopping audio", "audio stopped", [] { Media::Audio::Output::stop(); });
    if (size_t errors = wiiu_malloc_heap_errors())
        OSReport("malloc: %u bad frees or broken heap chunks during the exit, leaked\n", static_cast<unsigned>(errors));
}

// What the waiting thread keeps in its frame, and the ready one in r28.
constexpr uint32_t kWaitingMarker = 0x57414954;
constexpr uint32_t kReadyMarker = 0x52454144;

static unsigned microsecondsSince(OSTime start)
{
    return static_cast<unsigned>(OSTicksToMicroseconds(OSGetSystemTime() - start));
}

// A script thread parked on a condition, the way the engine thread waits out a collection, with a
// marker in its frame. The stack the collector copies, from the saved stack pointer up, has to
// hold it.
static std::string checkWaitingThread()
{
    Lock lock;
    Condition condition;
    bool done = false;
    std::atomic<OSThread*> waiter { nullptr };
    std::atomic<uintptr_t> markerAddress { 0 };
    std::atomic<uint32_t> core { 0 };
    auto thread = Thread::create("suspend check"_s, [&] {
        volatile uint32_t marker = kWaitingMarker;
        markerAddress = reinterpret_cast<uintptr_t>(&marker);
        core = OSGetCoreId();
        waiter = OSGetCurrentThread();
        Locker locker { lock };
        while (!done)
            condition.wait(lock);
    }, ThreadType::JavaScript);
    for (int tries = 0; tries < 1000 && !(waiter && waiter.load()->state == OS_THREAD_STATE_WAITING); ++tries)
        OSSleepTicks(OSMillisecondsToTicks(1));
    char line[200];
    int used = snprintf(line, sizeof(line), "waiting thread on core %u, affinity %x, state %u: ", static_cast<unsigned>(core),
        waiter ? static_cast<unsigned>(OSGetThreadAffinity(waiter)) : 0, waiter ? static_cast<unsigned>(waiter.load()->state) : 0);
    {
        ThreadSuspendLocker locker;
        OSTime start = OSGetSystemTime();
        auto suspended = thread->suspend(locker);
        uintptr_t stackPointer = 0;
        bool markerCopied = false;
        if (suspended) {
            PlatformRegisters registers;
            thread->getRegisters(locker, registers);
            stackPointer = reinterpret_cast<uintptr_t>(registers.stackPointer);
            auto origin = reinterpret_cast<uintptr_t>(thread->stack().origin());
            uintptr_t address = markerAddress;
            markerCopied = address >= stackPointer && address < origin && *reinterpret_cast<const volatile uint32_t*>(address) == kWaitingMarker;
            thread->resume(locker);
        }
        unsigned stopped = microsecondsSince(start);
        if (!suspended)
            snprintf(line + used, sizeof(line) - used, "suspend failed with %d", suspended.error());
        else {
            snprintf(line + used, sizeof(line) - used, "stopped for %u us, stack pointer %08x, marker at %08x %s%s", stopped,
                static_cast<unsigned>(stackPointer), static_cast<unsigned>(markerAddress),
                markerCopied ? "in the copied stack" : "NOT in the copied stack", OSIsInterruptEnabled() ? "" : ", interrupts still off");
        }
    }

    {
        Locker locker { lock };
        done = true;
    }
    condition.notifyAll();
    thread->waitForCompletion();
    return line;
}

// A script thread below this one's priority, stopped in a loop that keeps a marker in r28 and makes
// no calls. Its stack pointer and r28 have to come back as the loop left them.
static std::string checkReadyThread()
{
    std::atomic<uint32_t> stop { 0 };
    std::atomic<uintptr_t> stackPointerInLoop { 0 };
    std::atomic<OSThread*> spinner { nullptr };
    std::atomic<uint32_t> core { 0 };
    int32_t below = OSGetThreadPriority(OSGetCurrentThread()) + 1;
    auto thread = Thread::create("suspend check"_s, [&] {
        core = OSGetCoreId();
        spinner = OSGetCurrentThread();
        // Now it only runs while the checking thread waits.
        OSSetThreadPriority(OSGetCurrentThread(), below);
        // The stack pointer goes out last, so whenever the checking thread sees it, r28 is set.
        asm volatile(
            "mr 28, %2\n\t"
            "stw 1, 0(%0)\n"
            "1:\n\t"
            "lwz 0, 0(%1)\n\t"
            "cmpwi 0, 0\n\t"
            "beq 1b"
            :
            : "b"(&stackPointerInLoop), "b"(&stop), "r"(kReadyMarker)
            : "r0", "r28", "cr0", "memory");
    }, ThreadType::JavaScript);
    for (int tries = 0; tries < 1000 && !stackPointerInLoop; ++tries)
        OSSleepTicks(OSMillisecondsToTicks(1));
    char line[200];
    int used = snprintf(line, sizeof(line), "ready thread on core %u, affinity %x, state %u: ", static_cast<unsigned>(core),
        spinner ? static_cast<unsigned>(OSGetThreadAffinity(spinner)) : 0, spinner ? static_cast<unsigned>(spinner.load()->state) : 0);
    {
        ThreadSuspendLocker locker;
        OSTime start = OSGetSystemTime();
        auto suspended = thread->suspend(locker);
        PlatformRegisters registers { };
        if (suspended) {
            thread->getRegisters(locker, registers);
            thread->resume(locker);
        }
        unsigned stopped = microsecondsSince(start);
        auto stackPointer = reinterpret_cast<uintptr_t>(registers.stackPointer);
        if (!stackPointerInLoop)
            snprintf(line + used, sizeof(line) - used, "never got to its loop");
        else if (!suspended)
            snprintf(line + used, sizeof(line) - used, "suspend failed with %d", suspended.error());
        else if (stackPointer == stackPointerInLoop && registers.gpr[28] == kReadyMarker && registers.gpr[1] == stackPointer)
            snprintf(line + used, sizeof(line) - used, "stopped for %u us, stack pointer %08x and r28 as the loop left them%s", stopped,
                static_cast<unsigned>(stackPointer), OSIsInterruptEnabled() ? "" : ", interrupts still off");
        else {
            snprintf(line + used, sizeof(line) - used, "stopped for %u us, stack pointer %08x (loop's %08x), r28 %08x (loop's %08x)", stopped,
                static_cast<unsigned>(stackPointer), static_cast<unsigned>(stackPointerInLoop), static_cast<unsigned>(registers.gpr[28]),
                static_cast<unsigned>(kReadyMarker));
        }
    }

    stop = 1;
    thread->waitForCompletion();
    return line;
}

void checkThreadSuspend(const std::function<void(const std::string&)>& log)
{
    log(checkWaitingThread());
    log(checkReadyThread());
}

void collectOnCollectorThread()
{
    auto& vm = WebCore::commonVM();
    JSC::JSLockHolder lock(vm);
    // This thread keeps the heap, so a collection it asks for runs on it at its next allocation.
    // Letting go of the heap right after asking hands the collection to the collector thread, and
    // taking the heap back waits while the collector has the world stopped.
    vm.heap.collectAsync(JSC::CollectionScope::Full);
    vm.heap.releaseAccess();
    vm.heap.acquireAccess();
}

ThreadStops threadStops()
{
    unsigned count;
    uint64_t longest;
    WTF::threadStopStatistics(count, longest);
    return { count, static_cast<double>(OSTicksToMicroseconds(longest)) };
}

// KEYBOARD_OK_GO, on unless it's 0. Read each time so a test can flip it. The log line comes once.
static bool okGoOn()
{
    const char* value = getenv("KEYBOARD_OK_GO");
    bool on = !value || strcmp(value, "0");
    static bool logged = false;
    if (!std::exchange(logged, true)) {
        OSReport("engine: KEYBOARD_OK_GO=%s, OK on the keyboard %s\n", value ? value : "(unset)",
            on ? "is a go: no line break typed, nothing sent when empty" : "sends a full Enter");
    }
    return on;
}

// KEYBOARD_REOPEN, on unless it's 0. Read each time so a test can flip it. The log line comes once.
static bool reopenOn()
{
    const char* value = getenv("KEYBOARD_REOPEN");
    bool on = !value || strcmp(value, "0");
    static bool logged = false;
    if (!std::exchange(logged, true)) {
        OSReport("engine: KEYBOARD_REOPEN=%s, a tap on the focused text field %s\n", value ? value : "(unset)",
            on ? "brings its keyboard back" : "is left to the page");
    }
    return on;
}

static TextField describeTextField(Element& element)
{
    TextField field;
    if (auto* control = dynamicDowncast<HTMLTextFormControlElement>(element)) {
        String value = control->value();
        field.value = toStdString(value);
        field.maxLength = control->maxLength();
    }
    field.placeholder = toStdString(element.attributeWithoutSynchronization(HTMLNames::placeholderAttr));
    if (auto* input = dynamicDowncast<HTMLInputElement>(element))
        field.password = input->isPasswordField();
    field.multiline = is<HTMLTextAreaElement>(element);
    // Read each time so a test can flip it. The log line comes once.
    const char* enterValue = getenv("KEYBOARD_ENTER_ON_OK");
    bool enterSwitch = !enterValue || strcmp(enterValue, "0");
    static bool enterLogged = false;
    if (!std::exchange(enterLogged, true)) {
        OSReport("engine: KEYBOARD_ENTER_ON_OK=%s, OK on the keyboard %s\n", enterValue ? enterValue : "(unset)",
            enterSwitch ? "also sends Enter" : "only types the text");
    }
    int rows = -1;
    if (field.multiline) {
        auto parsed = parseHTMLInteger(element.attributeWithoutSynchronization(HTMLNames::rowsAttr));
        if (parsed)
            rows = parsed.value();
    }
    field.enterOnOk = enterSwitch && enterOnOk(field.multiline,
        toStdString(element.attributeWithoutSynchronization(HTMLNames::enterkeyhintAttr)), rows);
    // A search or chat box is one line, so a line break in it is left over from an Enter typed in.
    if (field.multiline && field.enterOnOk && okGoOn()) {
        std::string flat = singleLine(field.value);
        if (flat != field.value) {
            OSReport("engine: one-row textarea held line breaks, the keyboard opens without them\n");
            field.value = std::move(flat);
        }
    }
    return field;
}

struct KeyInfo {
    int virtualKey;
    ASCIILiteral key;
    ASCIILiteral code;
    ASCIILiteral identifier;
    ASCIILiteral text;
};

// What DOM sees for each key: the Windows key code most pages still read, and the key and code names.
static KeyInfo keyInfo(Key key)
{
    switch (key) {
    case Key::Up:
        return { VK_UP, "ArrowUp"_s, "ArrowUp"_s, "Up"_s, ""_s };
    case Key::Down:
        return { VK_DOWN, "ArrowDown"_s, "ArrowDown"_s, "Down"_s, ""_s };
    case Key::Left:
        return { VK_LEFT, "ArrowLeft"_s, "ArrowLeft"_s, "Left"_s, ""_s };
    case Key::Right:
        return { VK_RIGHT, "ArrowRight"_s, "ArrowRight"_s, "Right"_s, ""_s };
    case Key::Enter:
        return { VK_RETURN, "Enter"_s, "Enter"_s, "Enter"_s, "\r"_s };
    case Key::Escape:
        return { VK_ESCAPE, "Escape"_s, "Escape"_s, "U+001B"_s, ""_s };
    case Key::Backspace:
        return { VK_BACK, "Backspace"_s, "Backspace"_s, "U+0008"_s, ""_s };
    case Key::Tab:
        return { VK_TAB, "Tab"_s, "Tab"_s, "U+0009"_s, "\t"_s };
    case Key::PageUp:
        return { VK_PRIOR, "PageUp"_s, "PageUp"_s, "PageUp"_s, ""_s };
    case Key::PageDown:
        return { VK_NEXT, "PageDown"_s, "PageDown"_s, "PageDown"_s, ""_s };
    case Key::Home:
        return { VK_HOME, "Home"_s, "Home"_s, "Home"_s, ""_s };
    case Key::End:
        return { VK_END, "End"_s, "End"_s, "End"_s, ""_s };
    case Key::Space:
        return { VK_SPACE, " "_s, "Space"_s, "U+0020"_s, " "_s };
    case Key::MediaPlayPause:
        return { 415, "MediaPlayPause"_s, "MediaPlayPause"_s, "MediaPlayPause"_s, ""_s };
    case Key::MediaRewind:
        return { 412, "MediaRewind"_s, "MediaRewind"_s, "MediaRewind"_s, ""_s };
    case Key::MediaFastForward:
        return { 417, "MediaFastForward"_s, "MediaFastForward"_s, "MediaFastForward"_s, ""_s };
    case Key::BrowserSearch:
        return { VK_BROWSER_SEARCH, "BrowserSearch"_s, "BrowserSearch"_s, "BrowserSearch"_s, ""_s };
    case Key::BrowserHome:
        return { VK_BROWSER_HOME, "BrowserHome"_s, "BrowserHome"_s, "BrowserHome"_s, ""_s };
    case Key::ColorF0Red:
        return { 403, "ColorF0Red"_s, "ColorF0Red"_s, "ColorF0Red"_s, ""_s };
    case Key::ColorF1Green:
        return { 404, "ColorF1Green"_s, "ColorF1Green"_s, "ColorF1Green"_s, ""_s };
    case Key::ColorF2Yellow:
        return { 405, "ColorF2Yellow"_s, "ColorF2Yellow"_s, "ColorF2Yellow"_s, ""_s };
    case Key::ColorF3Blue:
        return { 406, "ColorF3Blue"_s, "ColorF3Blue"_s, "ColorF3Blue"_s, ""_s };
    case Key::Info:
        return { 457, "Info"_s, "Info"_s, "Info"_s, ""_s };
    case Key::ChannelUp:
        return { 427, "ChannelUp"_s, "ChannelUp"_s, "ChannelUp"_s, ""_s };
    case Key::ChannelDown:
        return { 428, "ChannelDown"_s, "ChannelDown"_s, "ChannelDown"_s, ""_s };
    }
    return { 0, ""_s, ""_s, ""_s, ""_s };
}

struct View::Impl {
    explicit Impl(PageIdentifier pageID)
        : pageID(pageID)
    {
    }

    // The page's address as the engine last gave it, for the compat log's origin.
    String pageURL;

    // WEBKIT_VIDEOPLAYER=0 in the environment leaves window.wiiu.videoplayer out whatever driver the
    // app gave the View.
    bool videoModeWanted()
    {
        static const bool off = [] {
            const char* value = getenv("WEBKIT_VIDEOPLAYER");
            return value && !strcmp(value, "0");
        }();
        return videoMode && !off;
    }

    void installVideoModeOn(JSGlobalContextRef context, const String& origin)
    {
        if (!videoModeWanted())
            return;
        auto error = installVideoMode(context, &videoMode, &pageCalls);
        if (!error.empty())
            OSReport("window.wiiu for %s: videoplayer failed: %s\n", origin.utf8().data(), error.c_str());
    }

    // Takes the player and discovery off the last page, and gives this one window.wiiu when it
    // comes from one of playerOrigins, with the player, or of bridgeOrigins. A "file://" origin counts
    // only for a page under /vol/content or a trusted folder. With a videoMode every other page gets a
    // window.wiiu of its videoplayer alone.
    void didClearMainWindowObject()
    {
        pageCalls.revoke();
        if (player)
            player->clear();
        if (discovery)
            discovery->clear();
        if (community)
            community->clear();
        if (connect)
            connect->clear();
        if (gamePad)
            gamePad->clear();
        releaseIdle();
        // A page's mute goes with it.
        if (sounds)
            sounds->setMuted(false);
        if (!player && bridgeOrigins.isEmpty() && !videoModeWanted())
            return;
        auto* frame = page->corePage() ? &WebKit::mainframe(*page->corePage()) : nullptr;
        if (!frame || !frame->document())
            return;
        auto origin = frame->document()->securityOrigin().toString();
        const auto& url = frame->document()->url();
        std::string path;
        if (url.protocolIsFile()) {
            CString text = url.fileSystemPath().utf8();
            path.assign(text.data(), text.length());
        }
        bool counts = LocalAccess::originCounts(origin.utf8().data(), url.protocolIsFile(), path);
        bool withPlayer = counts && player && playerOrigins.contains(origin);
        bool withBridge = withPlayer || (counts && bridgeOrigins.contains(origin));
        if (!withBridge && !videoModeWanted())
            return;
        auto context = page->topLevelFrame().jsContext();
        if (!context)
            return;
        if (!withBridge) {
            installBridge(context, nullptr, nullptr, nullptr, nullptr);
            installVideoModeOn(context, origin);
            return;
        }
        if (withPlayer)
            player->install(*frame, context);
        auto* playerObject = withPlayer ? player->object() : nullptr;
        // WEBKIT_BRIDGE_CAPABILITIES=0 in the environment leaves version, capabilities and has() out.
        static const bool capabilitiesOff = [] {
            const char* value = getenv("WEBKIT_BRIDGE_CAPABILITIES");
            return value && !strcmp(value, "0");
        }();
        if (capabilitiesOff) {
            // Only the player and videoplayer are left, so a page without either gets no window.wiiu at all.
            if (!playerObject && !videoModeWanted()) {
                OSReport("window.wiiu for %s: none, no player and WEBKIT_BRIDGE_CAPABILITIES=0\n", origin.utf8().data());
                return;
            }
            installBridge(context, playerObject, nullptr, nullptr, nullptr);
            installVideoModeOn(context, origin);
            OSReport("window.wiiu for %s: no version or capabilities, WEBKIT_BRIDGE_CAPABILITIES=0\n", origin.utf8().data());
            return;
        }
        // WEBKIT_DISCOVERY=0 in the environment leaves window.wiiu.discovery out whatever ports the
        // app allows.
        static const bool discoveryOff = [] {
            const char* value = getenv("WEBKIT_DISCOVERY");
            return value && !strcmp(value, "0");
        }();
        JSObjectRef discoveryObject = nullptr;
        if (discovery && discoveryOff)
            OSReport("window.wiiu for %s: no discovery, WEBKIT_DISCOVERY=0\n", origin.utf8().data());
        else if (discovery) {
            discovery->install(context);
            discoveryObject = discovery->object();
        }
        // WEBKIT_CONNECT=0 in the environment leaves window.wiiu.connect out whatever driver the app
        // gave the View.
        static const bool connectOff = [] {
            const char* value = getenv("WEBKIT_CONNECT");
            return value && !strcmp(value, "0");
        }();
        JSObjectRef connectObject = nullptr;
        if (connect && connectOff)
            OSReport("window.wiiu for %s: no connect, WEBKIT_CONNECT=0\n", origin.utf8().data());
        else if (connect) {
            connect->install(context);
            connectObject = connect->object();
        }
        // WEBKIT_GAMEPAD=0 in the environment leaves window.wiiu.gamepad out whatever the app hands it.
        static const bool gamePadOff = [] {
            const char* value = getenv("WEBKIT_GAMEPAD");
            return value && !strcmp(value, "0");
        }();
        JSObjectRef gamePadObject = nullptr;
        if (gamePad && gamePadOff)
            OSReport("window.wiiu for %s: no gamepad, WEBKIT_GAMEPAD=0\n", origin.utf8().data());
        else if (gamePad) {
            std::string gamePadError;
            gamePad->install(context, gamePadError);
            gamePadObject = gamePad->object();
            if (!gamePadObject)
                OSReport("window.wiiu for %s: no gamepad, its script failed: %s\n", origin.utf8().data(), gamePadError.c_str());
        }
        auto capabilities = capabilitiesFor(*frame->document(), withPlayer, discoveryObject != nullptr);
        capabilities.connect = connectObject != nullptr;
        capabilities.gamePadObject = gamePadObject != nullptr;
        if (sounds)
            capabilities.soundNames = sounds->names();
        if (remotes) {
            capabilities.remotes = true;
            capabilities.rumblePatterns = remotes->patterns();
            for (const RemoteInfo& remote : remotes->list()) {
                capabilities.rumble |= remote.rumble;
                capabilities.speaker |= remote.speaker;
            }
        }
        // WEBKIT_IDLE=0 in the environment leaves window.wiiu.idle out whatever Idle the app gave
        // the View.
        static const bool idleOff = [] {
            const char* value = getenv("WEBKIT_IDLE");
            return value && !strcmp(value, "0");
        }();
        if (idle && idleOff)
            OSReport("window.wiiu for %s: no idle, WEBKIT_IDLE=0\n", origin.utf8().data());
        capabilities.idle = idle && !idleOff;
        // WEBKIT_APP=0 in the environment leaves window.wiiu.app out, and WEBKIT_APP_ADDRESS=0 leaves
        // its address empty.
        static const bool appOff = [] {
            const char* value = getenv("WEBKIT_APP");
            return value && !strcmp(value, "0");
        }();
        static const bool appAddressOff = [] {
            const char* value = getenv("WEBKIT_APP_ADDRESS");
            return value && !strcmp(value, "0");
        }();
        if (appOff)
            OSReport("window.wiiu for %s: no app, WEBKIT_APP=0\n", origin.utf8().data());
        capabilities.app = !appOff;
        capabilities.appAddress = !appOff && !appAddressOff;
        capabilities.cookieControl = cookieControl;
        if (cookieControl) {
            const char* seal = getenv("WEBKIT_COOKIE_JAR_SEAL");
            capabilities.cookiesSealed = seal && !strcmp(seal, "1") && cookiesKeptOnDisk();
        }
        capabilities.chat = client.chatStart && client.chatUpdate;
        // WEBKIT_WAKE=0 in the environment leaves window.wiiu.wake out whatever the app gave the View.
        static const bool wakeOff = [] {
            const char* value = getenv("WEBKIT_WAKE");
            return value && !strcmp(value, "0");
        }();
        if (wake && wakeOff)
            OSReport("window.wiiu for %s: no wake, WEBKIT_WAKE=0\n", origin.utf8().data());
        capabilities.wake = wake && !wakeOff;
        capabilities.trailer = bool(client.trailer);
        // WEBKIT_COMMUNITY=0 in the environment leaves window.wiiu.community out whatever the app gave the View.
        static const bool communityOff = [] {
            const char* value = getenv("WEBKIT_COMMUNITY");
            return value && !strcmp(value, "0");
        }();
        if (community && communityOff)
            OSReport("window.wiiu for %s: no community, WEBKIT_COMMUNITY=0\n", origin.utf8().data());
        capabilities.community = community && !communityOff;
        auto error = installBridge(context, playerObject, discoveryObject, connectObject, &capabilities, gamePadObject);
        if (!error.empty())
            OSReport("window.wiiu for %s: version, capabilities and has() failed: %s\n", origin.utf8().data(), error.c_str());
        else
            OSReport("window.wiiu %s for %s: %s\n", bridgeVersionString().c_str(), origin.utf8().data(), capabilitiesJSON(capabilities).c_str());
        installVideoModeOn(context, origin);
        auto lifecycleError = installLifecycle(context, client.exitRequested ? &client.exitRequested : nullptr, &pageCalls);
        if (!lifecycleError.empty())
            OSReport("window.wiiu for %s: foreground and exit failed: %s\n", origin.utf8().data(), lifecycleError.c_str());
        if (capabilities.app) {
            auto appError = installApp(context, client.exitRequested ? &client.exitRequested : nullptr, capabilities.appAddress ? &appAddress : nullptr, &pageCalls);
            if (!appError.empty())
                OSReport("window.wiiu for %s: app failed: %s\n", origin.utf8().data(), appError.c_str());
        }
        if (capabilities.wake) {
            auto wakeError = installWake(context, &wake, &pageCalls);
            if (!wakeError.empty())
                OSReport("window.wiiu for %s: wake failed: %s\n", origin.utf8().data(), wakeError.c_str());
        }
        if (capabilities.community) {
            auto communityError = community->install(context);
            if (!communityError.empty())
                OSReport("window.wiiu for %s: community failed: %s\n", origin.utf8().data(), communityError.c_str());
        }
        if (capabilities.trailer) {
            auto trailerError = installTrailer(context, &client.trailer, &pageCalls);
            if (!trailerError.empty())
                OSReport("window.wiiu for %s: trailer failed: %s\n", origin.utf8().data(), trailerError.c_str());
        }
        if (capabilities.chat) {
            auto chatError = installChat(context, &client.chatStart, &client.chatUpdate, &client.chatMessages, &client.chatEmotes, &client.chatNotice, &pageCalls);
            if (!chatError.empty())
                OSReport("window.wiiu for %s: chat failed: %s\n", origin.utf8().data(), chatError.c_str());
        }
        if (!capabilities.soundNames.empty()) {
            auto soundError = installSound(context, &sounds, capabilities.soundNames, &pageCalls);
            if (!soundError.empty())
                OSReport("window.wiiu for %s: sound failed: %s\n", origin.utf8().data(), soundError.c_str());
        }
        if (capabilities.remotes) {
            auto inputError = installInput(context, &remotes, capabilities.rumblePatterns, &pageCalls);
            if (!inputError.empty())
                OSReport("window.wiiu for %s: input failed: %s\n", origin.utf8().data(), inputError.c_str());
        }
        if (capabilities.cookieControl) {
            auto cookiesError = installCookies(context, capabilities.cookiesSealed);
            if (!cookiesError.empty())
                OSReport("window.wiiu for %s: cookies failed: %s\n", origin.utf8().data(), cookiesError.c_str());
        }
        if (capabilities.idle) {
            auto idleError = installIdle(context, &idle, &idleNotify, &pageCalls);
            if (!idleError.empty())
                OSReport("window.wiiu for %s: idle failed: %s\n", origin.utf8().data(), idleError.c_str());
            else
                idleContext = JSGlobalContextRetain(context);
        }
    }

    // Lets go of the last page's notify function and its context.
    void releaseIdle()
    {
        if (!idleNotify)
            return;
        JSValueUnprotect(idleContext, idleNotify);
        JSGlobalContextRelease(idleContext);
        idleNotify = nullptr;
        idleContext = nullptr;
    }

    // What this build, the app and this View give the page, read as its window object is made.
    Capabilities capabilitiesFor(Document& document, bool withPlayer, bool withDiscovery)
    {
        Capabilities capabilities;
        capabilities.player = withPlayer;
        if (withDiscovery)
            capabilities.discoveryPorts = discovery->ports();
        if (withPlayer)
            capabilities.playerFeatures = player->player().features();
        capabilities.keyboard = static_cast<bool>(client.textFieldFocused);
        capabilities.input = input;
        auto& corePage = *page->corePage();
        auto& settings = corePage.settings();
        capabilities.cookies = corePage.cookieJar().cookiesEnabled(document);
        capabilities.localStorage = settings.localStorageEnabled();
        capabilities.indexedDB = settings.indexedDBAPIEnabled();
        // The cookie jar can fall back to memory at any open, so this asks it as the page's
        // window object is made.
        capabilities.persistentStorage = cookiesKeptOnDisk();
        capabilities.mappedHosts = mappedHosts();
#if ENABLE(VIDEO)
        capabilities.video = true;
        capabilities.slowestRate = elementSlowestRate;
        capabilities.fastestRate = elementFastestRate;
#endif
#if ENABLE(MEDIA_SOURCE)
        capabilities.mediaSource = settings.mediaSourceEnabled();
#endif
#if ENABLE(VIDEO)
        capabilities.matroska = Media::FfmpegDemuxer::hasFormat("matroska");
#endif
#if ENABLE(WEB_AUDIO)
        capabilities.webAudio = settings.webAudioEnabled();
#endif
        capabilities.compositing = page->compositing();
        capabilities.exit = static_cast<bool>(client.exitRequested);
        capabilities.videoplayer = videoModeWanted();
        return capabilities;
    }

    PageIdentifier pageID;
    RefPtr<WebKit::WebPage> page;
    ViewClient client;
    String userAgent;
    std::unique_ptr<PlayerBinding> player;
    std::unique_ptr<DiscoveryBinding> discovery;
    // The app's window.wiiu.wake, kept across page loads so the rate limit holds across them.
    std::unique_ptr<Wake::Service> wake;
    // The app's window.wiiu.community, kept across page loads so the gap and an open post screen
    // hold across them.
    std::unique_ptr<CommunityBinding> community;
    std::unique_ptr<GamePadBinding> gamePad;
    std::unique_ptr<ConnectBinding> connect;
    VideoMode::Driver* videoMode { nullptr };
    // The app's, for window.wiiu.sound. The page's play() and mute() read it at each call.
    Sounds* sounds { nullptr };
    Remotes* remotes { nullptr };
    // The app's, for window.wiiu.idle. The page's state, keepAwake() and setCard() read it at each
    // call.
    Idle* idle { nullptr };
    // window.wiiu.cookies for the pages that get window.wiiu.
    bool cookieControl { false };
    // What installIdle handed back for this page, null when it has no idle.
    JSGlobalContextRef idleContext { nullptr };
    JSObjectRef idleNotify { nullptr };
    // What window.wiiu.app.address reads, each time the page asks.
    std::function<std::string()> appAddress { consoleAddress };
    // The native functions this page's window.wiiu calls through, all pointing into this Impl.
    BridgeCalls pageCalls;
    Vector<String> playerOrigins;
    Vector<String> bridgeOrigins;
    View::Input input;
    int width { 0 };
    int height { 0 };
    bool pointerDown { false };
    FieldTap fieldTap;
};

View::View(int width, int height, ViewClient&& client, uint32_t* pixels, int stride)
    : m_impl(new Impl(PageIdentifier::generate()))
{
    auto* impl = m_impl;
    impl->client = std::move(client);
    impl->width = width;
    impl->height = height;

    auto& process = WebKit::WebProcess::singleton();
    process.createWebPage(impl->pageID, WebKit::WebPageCreationParameters { });
    impl->page = process.webPage(impl->pageID);
    auto& page = *impl->page;

    page._fChangedTitle = [impl](const String& title) {
        if (impl->client.titleChanged)
            impl->client.titleChanged(toStdString(title));
    };
    page._fChangedURL = [impl](const String& url) {
        impl->pageURL = url;
        if (impl->client.urlChanged)
            impl->client.urlChanged(toStdString(url));
    };
    page._fDidStartLoading = [impl] {
        if (impl->client.loadStarted)
            impl->client.loadStarted();
    };
    page._fDidStopLoading = [impl] {
        if (impl->client.loadFinished)
            impl->client.loadFinished();
    };
    page._fDidFailWithError = [impl](const ResourceError& error) {
        // Checks the link, for the log, when curl failed it and it isn't a stop.
        if (!error.isCancellation() && error.domain() == "CurlErrorDomain"_s)
            linkUp();
        if (impl->client.loadFailed)
            impl->client.loadFailed(toStdString(error.failingURL().string()), toStdString(error.localizedDescription()));
    };
    page._fConsole = [impl](const String& url, const String& message, int level, unsigned line, unsigned) {
        CompatSink::get().note(impl->pageURL.isEmpty() ? url : impl->pageURL, level, message);
        if (impl->client.consoleMessage)
            impl->client.consoleMessage(toStdString(url), line, toStdString(message));
        else
            Biscotti::Log::console(toStdString(url), line, Biscotti::Log::consoleLevel(level), toStdString(message));
    };
    page._fAlert = [impl](const String& message) {
        if (impl->client.alert)
            impl->client.alert(toStdString(message));
    };
    page._fDidClearMainWindowObject = [impl] {
        impl->didClearMainWindowObject();
    };
    page._fTextFieldFocusChanged = [impl](Element* element) {
        impl->fieldTap.focusChanged();
        if (!element) {
            if (impl->client.textFieldBlurred)
                impl->client.textFieldBlurred();
            return;
        }
        if (impl->client.textFieldFocused)
            impl->client.textFieldFocused(describeTextField(*element));
    };

    if (pixels)
        page.setPaintBuffer(pixels, stride);
    page.setScreenSize(width, height);
    page.setVisibleSize(width, height);
    page.goVisible();
    page.goActive();
}

View::~View()
{
    CompatSink::get().flush();
    m_impl->pageCalls.revoke();
    m_impl->player = nullptr;
    m_impl->discovery = nullptr;
    m_impl->wake = nullptr;
    m_impl->community = nullptr;
    m_impl->gamePad = nullptr;
    m_impl->connect = nullptr;
    m_impl->releaseIdle();
    m_impl->page->clearDelegateCallbacks();
    m_impl->page->willBeDisposed();
    WebKit::WebProcess::singleton().removeWebPage(m_impl->pageID);
    delete m_impl;
}

void View::load(const std::string& url)
{
    m_impl->page->load(url.c_str());
}

void View::loadErrorPage(const std::string& html, const std::string& url)
{
    m_impl->page->loadErrorPage(toString(html), URL { toString(url) });
}

void View::loadHTML(const std::string& html, const std::string& baseURL)
{
    m_impl->page->loadData(html.data(), html.size(), baseURL.c_str());
}

void View::setAdBlocking(bool enabled)
{
    m_impl->page->setAdBlockingEnabled(enabled);
}

unsigned View::blockedRequests()
{
    return m_impl->page->blockedRequests();
}

bool View::stoppedScript()
{
    const void* stopped = guardStoppedGlobal.load();
    auto* corePage = m_impl->page->corePage();
    if (!stopped || !corePage)
        return false;
    for (RefPtr frame = &corePage->mainFrame(); frame; frame = frame->tree().traverseNext()) {
        RefPtr localFrame = dynamicDowncast<LocalFrame>(*frame);
        if (!localFrame || static_cast<const void*>(static_cast<JSC::JSGlobalObject*>(localFrame->script().globalObject(mainThreadNormalWorldSingleton()))) != stopped)
            continue;
        if (!guardStoppedGlobal.compare_exchange_strong(stopped, nullptr))
            return false;
        OSReport("memory: the stopped script was running in %s\n", localFrame->isMainFrame() ? "a page's main frame" : "a page's subframe");
        return true;
    }
    return false;
}

void View::setUserAgent(const std::string& userAgent)
{
    m_impl->userAgent = toString(userAgent);
    auto* impl = m_impl;
    m_impl->page->_fUserAgentForURL = [impl](const String&) {
        return impl->userAgent;
    };
}

void View::runJavaScript(const std::string& script)
{
    m_impl->page->run(script.c_str());
}

WebKit::WebPage& View::page()
{
    return *m_impl->page;
}

void View::setCompositing(bool compositing)
{
    m_impl->page->setCompositing(compositing);
}

bool View::composite()
{
    return m_impl->page->composite();
}

const GX2Texture* View::compositedTexture()
{
    return m_impl->page->compositedTexture();
}

void View::textureShown(const GX2Texture* texture, uint64_t gpuTimestamp)
{
    m_impl->page->compositedTextureShown(texture, gpuTimestamp);
}

View::CompositeCosts View::lastCompositeCosts() const
{
    auto& costs = m_impl->page->lastCompositeCosts();
    CompositeCosts copy;
    copy.update = costs.update;
    copy.paint = costs.paint;
    copy.draw = costs.draw;
    copy.paintedTiles = costs.paintedTiles;
    copy.paintedPixels = costs.paintedPixels;
    copy.gpuWaits = costs.gpuWaits;
    copy.layers = costs.layers;
    copy.paintingLayers = costs.paintingLayers;
    copy.biggestLayerWidth = costs.biggestLayerWidth;
    copy.biggestLayerHeight = costs.biggestLayerHeight;
    copy.layersPainted = costs.layersPainted;
    copy.wholeLayersPainted = costs.wholeLayersPainted;
    copy.newOrResizedLayersPainted = costs.newOrResizedLayersPainted;
    copy.biggestPaintWidth = costs.biggestPaintWidth;
    copy.biggestPaintHeight = costs.biggestPaintHeight;
    copy.biggestPaintLayerWidth = costs.biggestPaintLayerWidth;
    copy.biggestPaintLayerHeight = costs.biggestPaintLayerHeight;
    copy.paintAlloc = costs.paintAlloc;
    copy.paintWalk = costs.paintWalk;
    copy.paintRecord = costs.paintRecord;
    copy.paintReplay = costs.paintReplay;
    copy.paintGlyphs = costs.paintGlyphs;
    copy.paintOperations = costs.paintOperations;
    copy.uploadWait = costs.uploadWait;
    copy.uploadCopy = costs.uploadCopy;
    copy.uploadFlush = costs.uploadFlush;
    copy.tilesInPlace = costs.tilesInPlace;
    copy.tilesThroughBuffer = costs.tilesThroughBuffer;
    copy.tilesInView = costs.tilesInView;
    copy.tilesNearView = costs.tilesNearView;
    copy.tilesWaiting = costs.tilesWaiting;
    copy.draws = costs.draws;
    copy.contextStates = costs.contextStates;
    copy.biggestPaintLayerName = toStdString(costs.biggestPaintLayerName);
    return copy;
}

bool View::paint(const std::function<void(const uint32_t* pixels, int stride, int x, int y, int width, int height)>& copyTile)
{
    bool painted = false;
    m_impl->page->paint([&](cairo_surface_t* surface, const int x, const int y, const int width, const int height) {
        auto* pixels = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(surface));
        copyTile(pixels, cairo_image_surface_get_stride(surface), x, y, width, height);
        painted = true;
    });
    return painted;
}

bool View::wantsFrame() const
{
    return m_impl->page->wantsFrame();
}

bool View::key(Key key, bool down)
{
    auto info = keyInfo(key);
    String text = info.text;
    auto now = WallTime::now();
    if (!down) {
        PlatformKeyboardEvent event(PlatformEvent::Type::KeyUp, text, text, info.key, info.code, info.identifier, info.virtualKey, false, false, false, { }, now);
        return m_impl->page->handleKeyEvent(event);
    }

    WebCore::MediaStartsWiiU::noteInput(key == Key::Enter ? "A press" : "button press");

    // A key press is a raw keydown for keydown handlers, then a char for keypress and text input.
    PlatformKeyboardEvent keyDown(PlatformEvent::Type::KeyDown, text, text, info.key, info.code, info.identifier, info.virtualKey, false, false, false, { }, now);
    keyDown.disambiguateKeyDownEvent(PlatformEvent::Type::RawKeyDown);
    bool handled = m_impl->page->handleKeyEvent(keyDown);
    if (!text.isEmpty()) {
        PlatformKeyboardEvent keyPress(PlatformEvent::Type::KeyDown, text, text, info.key, info.code, info.identifier, info.virtualKey, false, false, false, { }, now);
        keyPress.disambiguateKeyDownEvent(PlatformEvent::Type::Char);
        handled |= m_impl->page->handleKeyEvent(keyPress);
    }
    return handled;
}

bool View::okSendsEnter(bool fieldEnterOnOk, const std::string& committed)
{
    bool go = okGoOn();
    bool sends = enterAfterOk(fieldEnterOnOk, committed, go);
    if (fieldEnterOnOk && !sends)
        OSReport("engine: keyboard OK with nothing typed, no Enter sent\n");
    return sends;
}

bool View::enterForOk()
{
    if (!okGoOn()) {
        key(Key::Enter, true);
        key(Key::Enter, false);
        return true;
    }
    auto info = keyInfo(Key::Enter);
    String text = info.text;
    auto now = WallTime::now();
    auto& page = *m_impl->page;
    auto* corePage = page.corePage();
    RefPtr<LocalFrame> frame = corePage ? corePage->focusController().focusedOrMainFrame() : nullptr;
    RefPtr element = frame && frame->document() ? frame->document()->focusedElement() : nullptr;
    RefPtr textarea = dynamicDowncast<HTMLTextAreaElement>(element.get());
    // A text area or an editable element turns the character into a line break.
    bool breaksLine = textarea || (element && element->isContentEditable());

    PlatformKeyboardEvent keyDown(PlatformEvent::Type::KeyDown, text, text, info.key, info.code, info.identifier, info.virtualKey, false, false, false, { }, now);
    keyDown.disambiguateKeyDownEvent(PlatformEvent::Type::RawKeyDown);
    bool handled = page.handleKeyEvent(keyDown);
    if (handled)
        OSReport("engine: keyboard OK: the page handled the Enter keydown\n");
    else if (!breaksLine) {
        PlatformKeyboardEvent keyPress(PlatformEvent::Type::KeyDown, text, text, info.key, info.code, info.identifier, info.virtualKey, false, false, false, { }, now);
        keyPress.disambiguateKeyDownEvent(PlatformEvent::Type::Char);
        page.handleKeyEvent(keyPress);
    } else if (textarea) {
        // No keypress for a textarea, so nothing submits it. The form does what an input's Enter does.
        if (RefPtr form = textarea->form()) {
            UserGestureIndicator gesture(IsProcessingUserGesture::Yes, &textarea->document());
            form->requestSubmit(nullptr);
            OSReport("engine: keyboard OK: the page left the Enter keydown alone, the form is submitted\n");
        } else
            OSReport("engine: keyboard OK: the page left the Enter keydown alone, the textarea has no form\n");
    }
    PlatformKeyboardEvent keyUp(PlatformEvent::Type::KeyUp, text, text, info.key, info.code, info.identifier, info.virtualKey, false, false, false, { }, now);
    page.handleKeyEvent(keyUp);
    return true;
}

static RefPtr<Element> focusedTextFieldElement(WebKit::WebPage&, RefPtr<LocalFrame>&);

bool View::pointer(Pointer pointer, int x, int y)
{
    IntPoint position(x, y);
    switch (pointer) {
    case Pointer::Down: {
        m_impl->pointerDown = true;
        RefPtr<LocalFrame> frame;
        m_impl->fieldTap.down(reinterpret_cast<uintptr_t>(focusedTextFieldElement(*m_impl->page, frame).get()));
        return m_impl->page->handleMouseEvent(PlatformEvent::Type::MousePressed, position, MouseButton::Left, 1);
    }
    case Pointer::Move:
        return m_impl->page->handleMouseEvent(PlatformEvent::Type::MouseMoved, position, m_impl->pointerDown ? MouseButton::Left : MouseButton::None, 0);
    case Pointer::Up: {
        m_impl->pointerDown = false;
        WebCore::MediaStartsWiiU::noteInput("tap");
        bool handled = m_impl->page->handleMouseEvent(PlatformEvent::Type::MouseReleased, position, MouseButton::Left, 1);
        // The page's click handlers have run by now, so focus is where the tap left it.
        RefPtr<LocalFrame> frame;
        RefPtr element = focusedTextFieldElement(*m_impl->page, frame);
        bool inside = element && element->boundingBoxInRootViewCoordinates().contains(position);
        if (m_impl->fieldTap.up(reinterpret_cast<uintptr_t>(element.get()), inside) && reopenOn()) {
            OSReport("engine: keyboard reopen: tap on the text field that has focus\n");
            auto field = describeTextField(*element);
            if (m_impl->client.textFieldTapped)
                m_impl->client.textFieldTapped(field);
            else if (m_impl->client.textFieldFocused)
                m_impl->client.textFieldFocused(field);
        }
        return handled;
    }
    case Pointer::Leave:
        m_impl->pointerDown = false;
        m_impl->fieldTap.cancel();
        // x and y don't matter: the move goes to a point outside the view, from where nothing
        // under it is still hovered.
        return m_impl->page->handleMouseEvent(PlatformEvent::Type::MouseMoved, IntPoint(-1, -1), MouseButton::None, 0);
    }
    return false;
}

bool View::scroll(int deltaX, int deltaY)
{
    // A positive delta moves the view down or right; a wheel's delta points the other way.
    return m_impl->page->handleWheelEvent(IntPoint(m_impl->width / 2, m_impl->height / 2), -deltaX, -deltaY);
}

bool View::scroll(int deltaX, int deltaY, const ScrollAt& at)
{
    return m_impl->page->handleWheelEvent(IntPoint(at.x, at.y), -deltaX, -deltaY, static_cast<int>(at.phase), std::max(0.0, at.ageMs));
}

bool View::wantsRawPointer(int x, int y)
{
    return m_impl->page->wantsRawPointer(IntPoint(x, y));
}

// The focused text field and its frame, or null.
static RefPtr<Element> focusedTextFieldElement(WebKit::WebPage& page, RefPtr<LocalFrame>& frame)
{
    auto* corePage = page.corePage();
    frame = corePage ? corePage->focusController().focusedOrMainFrame() : nullptr;
    RefPtr element = frame && frame->document() ? frame->document()->focusedElement() : nullptr;
    if (!element || !element->isTextField() || element->isDisabledFormControl())
        return nullptr;
    return element;
}

bool View::focusedTextField(TextField& field)
{
    RefPtr<LocalFrame> frame;
    RefPtr element = focusedTextFieldElement(*m_impl->page, frame);
    if (!element)
        return false;
    field = describeTextField(*element);
    return true;
}

bool View::setTextFieldValue(const std::string& text)
{
    RefPtr<LocalFrame> frame;
    RefPtr element = focusedTextFieldElement(*m_impl->page, frame);
    if (!element)
        return false;
    // Everything in the field selected and then typed over, which is what the page's input events
    // expect from a keyboard.
    auto& editor = frame->editor();
    editor.command("SelectAll"_s).execute();
    if (text.empty())
        editor.command("Delete"_s).execute();
    else
        editor.command("InsertText"_s).execute(toString(text));
    return true;
}

void View::setPlayer(Player* player, const std::vector<std::string>& origins)
{
    // The old binding unloads its player and takes its object off the page on the way out.
    m_impl->player = nullptr;
    m_impl->playerOrigins.clear();
    if (!player)
        return;
    m_impl->player = std::make_unique<PlayerBinding>(*player);
    for (auto& origin : origins)
        m_impl->playerOrigins.append(toString(origin));
}

void View::setBridgeOrigins(const std::vector<std::string>& origins)
{
    m_impl->bridgeOrigins.clear();
    for (auto& origin : origins)
        m_impl->bridgeOrigins.append(toString(origin));
}

void View::setDiscovery(const std::vector<uint16_t>& ports)
{
    // The old binding stops its run and takes its object off the page on the way out.
    m_impl->discovery = nullptr;
    if (!ports.empty())
        m_impl->discovery = std::make_unique<DiscoveryBinding>(ports);
}

void View::setWake(bool on)
{
    m_impl->wake = nullptr;
    if (!on)
        return;
    m_impl->wake = std::make_unique<Wake::Service>();
    m_impl->wake->setLog([](const std::string& line) { OSReport("%s\n", line.c_str()); });
}

void View::setCommunity(const Community::Config& config)
{
    // The old binding takes its object off the page on the way out.
    m_impl->community = nullptr;
    auto merged = Community::configFromEnv(config);
    if (!merged.usable()) {
        OSReport("window.wiiu.community: left out, the app and the environment give no title id, access key and community\n");
        return;
    }
    m_impl->community = std::make_unique<CommunityBinding>(merged);
}

void View::setConnect(Connect::Driver* driver)
{
    // The old binding takes its object off the page on the way out.
    m_impl->connect = nullptr;
    if (driver)
        m_impl->connect = std::make_unique<ConnectBinding>(*driver);
}

void View::setVideoMode(VideoMode::Driver* driver)
{
    m_impl->videoMode = driver;
}

void View::setSounds(Sounds* sounds)
{
    m_impl->sounds = sounds;
}

void View::setRemotes(Remotes* remotes)
{
    m_impl->remotes = remotes;
}

void View::setIdle(Idle* idle)
{
    m_impl->idle = idle;
}

void View::setCookieControl(bool on)
{
    m_impl->cookieControl = on;
}

void View::idleChanged()
{
    if (!m_impl->idleNotify || !m_impl->idle)
        return;
    auto error = notifyIdle(m_impl->idleContext, m_impl->idleNotify, m_impl->idle->state());
    if (!error.empty())
        OSReport("window.wiiu.idle onchange threw: %s\n", error.c_str());
}

void View::setInput(const Input& input)
{
    m_impl->input = input;
}

void View::setGamePad(GamePad handlers)
{
    m_impl->gamePad = nullptr;
    if (handlers.setMapping || handlers.releaseKeys)
        m_impl->gamePad = std::make_unique<GamePadBinding>(std::move(handlers));
}

void View::gamePadButton(const char* name, uint32_t bit, bool down)
{
    if (m_impl->gamePad)
        m_impl->gamePad->button(name, bit, down);
}

void View::gamePadSticks(float leftX, float leftY, float rightX, float rightY)
{
    if (m_impl->gamePad)
        m_impl->gamePad->sticks(leftX, leftY, rightX, rightY);
}

std::vector<std::string> View::slowLoadReport()
{
    return m_impl->page->loadWatch().report(MonotonicTime::now().secondsSinceEpoch().milliseconds());
}

bool View::videoRect(int& x, int& y, int& width, int& height)
{
    if (m_impl->page->compositing()) {
        auto& box = m_impl->page->compositedVideoBox();
        if (!box)
            return false;
        x = box->x();
        y = box->y();
        width = box->width();
        height = box->height();
        return true;
    }
    auto* element = videoHole();
    auto* box = element ? dynamicDowncast<RenderBox>(element->renderer()) : nullptr;
    auto* frame = element ? element->document().frame() : nullptr;
    if (!box || !frame || !frame->view() || frame->page() != m_impl->page->corePage())
        return false;
    auto content = box->localToAbsoluteQuad(FloatRect(box->contentBoxRect())).enclosingBoundingBox();
    auto rect = frame->view()->contentsToRootView(content);
    if (rect.isEmpty())
        return false;
    x = rect.x();
    y = rect.y();
    width = rect.width();
    height = rect.height();
    return true;
}

} // namespace Biscotti
