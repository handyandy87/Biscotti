/*
 * The console's Miiverse library as Community's backend. Takes nn_olv.rpl from the app's launch
 * import when the app links one (biscotti_olv_import) and acquires it otherwise, finds which of the four
 * discovery hosts it holds, and opens the system post screen through nn::olv::UploadPostDataByPostApp
 * or the portal through nn::olv::StartPortalApp. UploadPostDataByPostApp only sends the switch
 * request, so the post's answer is read after the app has the foreground back: GetResultByPostApp,
 * then the uploaded post's id from GetResultWithUploadedPostDataByPostApp.
 * Every export is looked up by name either way, so a library that lacks one is a refusal or a
 * failure the page reads, never an unresolved call.
 * It runs on the console only: nothing in it can be tried on the Mac, and every step says so in the
 * log with a "console only" line.
 *
 * It never calls the account or token functions. The library gets its token on its own inside the
 * process, and nothing here reads, logs or stores an account value, a token, an id or a key.
 *
 * The library takes its title id and access key from the system's idea of the running title, which
 * ACPAssignTitlePatch sets from the app's title id and the app's own meta.xml answers for the access
 * key (olv_accesskey). The backend reads that meta back and refuses to post when its key isn't the
 * one the app's Config has, so a post can't go out under another identity.
 *
 * The setup (the account, SSL and title services, the title and nn::olv::Initialize) is the
 * process's: one run at a time across every backend, kept once it succeeded, and run ahead of the
 * first post when the Service prepares, so a tap normally goes straight to the post screen. Each
 * step logs its time, and no line carries a token, an account id, a key or a host.
 *
 * An app a Miiverse community or post started has the jump in its standard arguments. The backend
 * copies and checks it when it's made, before a post screen's answer replaces the arguments, and then
 * initializes the library with it so the jump can be read back.
 */

#include "Community.h"
#include "CommunityOlvJump.h"
#include "CommunityOlvPost.h"
#include "CommunityOlvSource.h"
#include "CommunityPlatform.h"
#include "MiiverseHosts.h"

#include <coreinit/debug.h>
#include <coreinit/dynload.h>
#include <coreinit/mcp.h>
#include <coreinit/time.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <nn/act.h>
#include <nn/acp/client.h>
#include <nn/acp/title.h>
#include <nsysnet/nssl.h>
#include <proc_ui/procui.h>
#include <string>
#include <sysapp/args.h>
#include <vector>

// OlvImport.cpp in an app that calls biscotti_olv_import, null in one that doesn't.
extern "C" uint32_t BiscottiOlvLaunchImport() __attribute__((weak));

namespace Biscotti {
namespace Community {

namespace {

// What the library answers for success, and the one a revival's own build answers with.
constexpr uint32_t kOk = 0;
constexpr uint32_t kRoseOk = 0x01100080u;

// UploadPostDataByPostAppParam::SetWork takes exactly 0x100000 bytes and builds the stamps' archive
// in them. InitializeParam's work buffer needs at least 0x10000, kept until Finalize. One size for both.
constexpr uint32_t kWorkBytes = 0x100000;
// The upload parameter's constructor writes about 5.6 KB, so this leaves room.
constexpr uint32_t kParamBytes = 0x2000;
constexpr uint32_t kMaxRangeBytes = 4 * 1024 * 1024;
// The text maximum installed before the body: the service's limit, under the library's ceiling.
constexpr uint32_t kPostTextMax = static_cast<uint32_t>(Limits { }.maxText);
static_assert(kPostTextMax <= kOlvBodyCeiling, "SetBodyTextMaxLength takes at most 255");
// The answer's uploaded post slot is 0xC208 bytes, so this leaves room. Zeroed, so a getter that
// copies nothing leaves no post id.
constexpr uint32_t kUploadedPostBytes = 0x10000;
// Where the foreground callbacks sit among the engine's other ProcUI callbacks. They only count.
constexpr uint32_t kForegroundPriority = 100;

// A copy of bytes in a 64-byte aligned block, which is what the image calls were tried with.
struct Copy {
    uint8_t* bytes { nullptr };
    explicit Copy(const std::vector<uint8_t>& from)
        : Copy(from.size())
    {
        if (bytes)
            memcpy(bytes, from.data(), from.size());
    }
    explicit Copy(size_t size)
    {
        bytes = static_cast<uint8_t*>(memalign(64, size + 1));
    }
    ~Copy() { free(bytes); }
    Copy(const Copy&) = delete;
    Copy& operator=(const Copy&) = delete;
};

// What nn::olv::Initialize takes: 0x40 bytes, the work buffer at 0x08 and its size at 0x0C.
struct InitParam {
    uint32_t flags;
    uint32_t reportTypes;
    void* work;
    uint32_t workSize;
    void* sysArgs;
    uint32_t sysArgsSize;
    uint8_t pad[0x28];
};
static_assert(sizeof(InitParam) == 0x40, "nn::olv::InitializeParam is 0x40 bytes");

void say(const char* format, ...)
{
    char text[200];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    OSReport("community: olv (console only): %s\n", text);
}

// Milliseconds on the system clock, for the timing lines. Every line uses the same clock, so a
// lifecycle line and a library line can be put side by side.
unsigned long long nowMs()
{
    return static_cast<unsigned long long>(OSTicksToMilliseconds(OSGetSystemTime()));
}

bool endsWith(const char* text, const char* tail)
{
    size_t length = strlen(text);
    size_t tailLength = strlen(tail);
    return length >= tailLength && !strcmp(text + length - tailLength, tail);
}

// Whether the loader lists a library whose name ends in `name`, read from its module list.
bool listed(const char* name)
{
    int32_t count = OSDynLoad_GetNumberOfRPLs();
    if (count <= 0)
        return false;
    uint32_t want = static_cast<uint32_t>(count) < 64 ? static_cast<uint32_t>(count) : 64;
    std::vector<OSDynLoad_NotifyData> infos(want);
    if (!OSDynLoad_GetRPLInfo(0, want, infos.data()))
        return false;
    for (uint32_t i = 0; i < want; ++i) {
        if (infos[i].name && endsWith(infos[i].name, name))
            return true;
    }
    return false;
}

// Says where nn_olv.rpl came from, once per process. Runs before the acquire, so `listed` is the
// loader's own answer and not the engine's.
void sayOlvSource()
{
    static bool said = false;
    if (said)
        return;
    said = true;
    bool linked = BiscottiOlvLaunchImport != nullptr;
    OlvSource source = olvSource(linked, listed("nn_olv.rpl"));
    if (linked)
        say("%s, Initialize stub at 0x%08X", olvSourceLine(source), static_cast<unsigned>(BiscottiOlvLaunchImport()));
    else
        say("%s", olvSourceLine(source));
}

// A release for the shutdown is the exit, and HOME's release that comes back is not.
uint32_t foregroundReleased(void*)
{
    bool shutdown = ProcUIInShutdown();
    if (shutdown)
        noteExiting();
    noteForeground(false);
    say("lifecycle release t=%llu shutdown=%u", nowMs(), static_cast<unsigned>(shutdown));
    return 0;
}

uint32_t exitReceived(void*)
{
    noteExiting();
    say("lifecycle exit t=%llu", nowMs());
    return 0;
}

uint32_t foregroundAcquired(void*)
{
    noteForeground(true);
    say("lifecycle acquire t=%llu", nowMs());
    return 0;
}

// The jump's payload, copied out of the standard arguments on the first call. Empty on an ordinary
// start and when the payload didn't check, which the log says with a fixed word.
const std::vector<uint8_t>& startupJump()
{
    static std::vector<uint8_t> payload;
    static bool taken = false;
    if (taken)
        return payload;
    taken = true;
    SYSStandardArgs args { };
    if (SYSGetStandardArgs(&args) || !olvAnchorNamed(args.anchorData, args.anchorSize, kOlvJumpAnchor))
        return payload;
    JumpCheck check = checkOlvJump(args.resultData, args.resultSize);
    if (check != JumpCheck::Ok) {
        say("the app jump didn't check: %s", jumpCheckWord(check));
        return payload;
    }
    auto* data = static_cast<const uint8_t*>(args.resultData);
    payload.assign(data, data + kOlvJumpBytes);
    say("started from a Miiverse jump");
    return payload;
}

// What nn::olv::Initialize set up, which is the process's: one Initialize at a time across every
// backend, and once one succeeded the rest use it. Only the thread running the setup touches the
// fields, and the others read them once Setup says it's ready.
struct OlvProcess {
    Setup setup;
    // The title id and access key the setup went with.
    uint64_t titleId { 0 };
    uint32_t accessKey { 0 };
    bool servicesStarted { false };
    // The library keeps the work buffer and the jump's parameter, so they're never freed.
    uint8_t* work { nullptr };
    uint8_t* mainApp { nullptr };
    bool jumpTried { false };
    bool jumpRead { false };
    Jump jump;
    // A reference to nn_olv.rpl taken once the setup succeeded, so the library stays loaded with
    // its setup when every backend that loaded it has gone.
    OSDynLoad_Module library { };
};

// Never destroyed, so a thread left running at the exit still has it.
OlvProcess& olvProcess()
{
    static OlvProcess& shared = *new OlvProcess;
    return shared;
}

// ProcUI can't give a callback back, so these stay for the process.
void watchForeground()
{
    static bool watching = false;
    if (watching)
        return;
    watching = true;
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, foregroundReleased, nullptr, kForegroundPriority);
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, foregroundAcquired, nullptr, kForegroundPriority);
    ProcUIRegisterCallback(PROCUI_CALLBACK_EXIT, exitReceived, nullptr, kForegroundPriority);
}

class OlvBackend : public Backend {
public:
    ~OlvBackend() override
    {
        if (m_library)
            OSDynLoad_Release(m_library);
    }

    const char* name() const override { return "olv"; }

    Revival revival() override
    {
        say("loading nn_olv.rpl to find the revival");
        if (!load())
            return Revival::None;
        HostScan scan;
        if (!scanLibrary(scan)) {
            say("the loader doesn't list nn_olv.rpl");
            return Revival::None;
        }
        RevivalDetection detection = revivalFromScan(scan);
        if (detection.conclusive && detection.revival == Revival::None) {
            say("the library points at Nintendo, which has no revival");
            return Revival::None;
        }
        if (detection.conclusive) {
            say("the library points at %s (%s)", revivalName(detection.revival), scanHostNames(scan).c_str());
            return detection.revival;
        }
        say("the library holds the hosts of %d services, not one (%s)", scan.servicesFound(), scanHostNames(scan).c_str());
        return Revival::None;
    }

    bool prepare(uint64_t titleId, uint32_t accessKey) override
    {
        if (!load() || canceled())
            return false;
        unsigned long long start = nowMs();
        say("prepare begin t=%llu", start);
        bool ready = setUp(titleId, accessKey);
        say("prepare end t=%llu dt=%llu ready=%u", nowMs(), nowMs() - start, static_cast<unsigned>(ready));
        return ready;
    }

    Reply post(uint64_t titleId, uint32_t accessKey, uint32_t communityId, const Post& post) override
    {
        if (!load())
            return { Outcome::Failed, "library" };
        if (canceled())
            return exitCanceled();
        say("post begin t=%llu setupReady=%u", nowMs(), static_cast<unsigned>(olvProcess().setup.ready()));
        bool ready = setUp(titleId, accessKey);
        // The first Initialize can take many seconds, and the app may have left the foreground or
        // begun exiting meanwhile.
        if (canceled())
            return exitCanceled();
        if (!ready)
            return { Outcome::Failed, "init" };
        if (post.spoiler && !m_setters.setFlags) {
            say("the library can't set the spoiler flag, so the post is refused");
            return { Outcome::Refused, refusalName(Refusal::Spoiler) };
        }
        if (communityId > kCommunityIdMax) {
            say("community id %u is above what the upload parameter takes, so the post is refused", communityId);
            return { Outcome::Refused, refusalName(Refusal::Community) };
        }
        const Extras& extras = post.extras;
        if (uint32_t missing = olvMissingFields(m_setters, extras))
            return unsupported(missing);

        std::vector<uint16_t> body, topic, searchKey;
        if (!utf8ToUtf16(post.text, body) || !utf8ToUtf16(post.topic, topic) || !utf8ToUtf16(post.searchKey, searchKey))
            return { Outcome::Failed, "screen" };
        body.push_back(0);
        topic.push_back(0);
        searchKey.push_back(0);
        std::vector<std::vector<uint16_t>> searchKeys(extras.searchKeys.size());
        for (size_t i = 0; i < searchKeys.size(); ++i) {
            if (!utf8ToUtf16(extras.searchKeys[i], searchKeys[i]))
                return { Outcome::Failed, "screen" };
            searchKeys[i].push_back(0);
        }
        std::vector<uint8_t> memoTga;
        if (extras.has(Field::BodyMemo) && !buildMemoTga(extras.bodyMemo.data(), extras.bodyMemo.size(), memoTga))
            return refusedField(Field::BodyMemo);

        // The setters that keep a pointer read these 64-byte aligned copies, and the launch call
        // packs them into the switch's arguments, so they stay until it returns. The stamp scratch
        // is only read during each AddStampData.
        Copy appData(extras.appData), image(extras.externalImage), thumbnail(extras.thumbnail), memo(memoTga);
        Copy stampScratch(extras.stamps.empty() ? 0 : kStampTgaMax);
        auto* param = static_cast<uint8_t*>(memalign(32, kParamBytes));
        auto* work = static_cast<uint8_t*>(memalign(32, kWorkBytes));
        if (!param || !work || !appData.bytes || !image.bytes || !thumbnail.bytes || !memo.bytes || !stampScratch.bytes) {
            free(param);
            free(work);
            say("no memory for the post screen's buffers");
            return { Outcome::Failed, "screen" };
        }
        ScreenshotAttachments shot;
        if (extras.has(Field::ExternalImage)) {
            AttachmentStatus status = buildScreenshotAttachments(image.bytes, extras.externalImage.size(), extras.has(Field::Thumbnail) ? thumbnail.bytes : nullptr,
                extras.thumbnail.size(), shot);
            if (status != AttachmentStatus::Ok) {
                free(param);
                free(work);
                say("the picture didn't check: %s", attachmentStatusNote(status));
                bool thumbnailFault = status == AttachmentStatus::ThumbnailBytes || status == AttachmentStatus::ThumbnailNotJpeg
                    || status == AttachmentStatus::ThumbnailDimensions || status == AttachmentStatus::TotalBytes;
                return refusedField(thumbnailFault && extras.has(Field::Thumbnail) ? Field::Thumbnail : Field::ExternalImage);
            }
        }

        memset(param, 0, kParamBytes);
        memset(work, 0, kWorkBytes);
        OlvPostFields fields;
        fields.work = work;
        fields.workBytes = kWorkBytes;
        fields.communityId = communityId;
        fields.bodyMax = kPostTextMax;
        fields.body = &body;
        fields.topic = &topic;
        fields.searchKey = &searchKey;
        fields.searchKeys = &searchKeys;
        fields.spoiler = post.spoiler;
        fields.feelingGiven = extras.has(Field::Feeling);
        fields.feeling = extras.feeling;
        if (extras.has(Field::ExternalUrl))
            fields.url = extras.externalUrl.c_str();
        if (extras.has(Field::AppData)) {
            fields.appData = appData.bytes;
            fields.appDataBytes = static_cast<uint32_t>(extras.appData.size());
        }
        if (extras.has(Field::ExternalImage))
            fields.image = &shot;
        if (extras.has(Field::BodyMemo)) {
            fields.memo = memo.bytes;
            fields.memoBytes = static_cast<uint32_t>(memoTga.size());
        }
        fields.stamps = &extras.stamps;
        fields.stampScratch = stampScratch.bytes;
        fields.canceled = [this] { return canceled(); };
        unsigned long long stepStart = 0;
        fields.trace = [&stepStart](const char* step, bool begin, uint32_t code) {
            unsigned long long now = nowMs();
            if (begin) {
                stepStart = now;
                say("step %s begin t=%llu", step, now);
            } else
                say("step %s end t=%llu dt=%llu rc=0x%08X", step, now, now - stepStart, code);
        };
        say("opening the post screen, text %u units, extras %s", static_cast<unsigned>(body.size() - 1), extras.given ? fieldList(extras.given).c_str() : "none");
        OlvLaunch launch = launchOlvPost(param, m_setters, fields);
        free(param);
        free(work);
        if (launch.canceled)
            return exitCanceled();
        const OlvFill& fill = launch.fill;
        if (!launch.launched) {
            if (fill.missing)
                say("%s isn't exported, so nothing is sent", olvStepName(fill.failed));
            else
                say("%s answered 0x%08X, so nothing is sent", olvStepName(fill.failed), fill.code);
            if (fill.fields)
                return unsupported(fill.fields);
            return { Outcome::Refused, refusalName(olvStepRefusal(fill.failed)) };
        }
        say("the post screen's switch request answered 0x%08X", launch.code);
        // Success here is only the switch request. What came of the post is read on the way back.
        Reply reply { Outcome::Failed, "screen" };
        if (launch.code == kOk || launch.code == kRoseOk)
            reply = { Outcome::Launched, "" };
        reply.passed = extras.given;
        return reply;
    }

    bool returnWaiting() override
    {
        SYSStandardArgs args { };
        auto got = static_cast<int32_t>(SYSGetStandardArgs(&args));
        if (got) {
            say("SYSGetStandardArgs answered %d", static_cast<int>(got));
            return false;
        }
        bool waiting = olvReturnEnvelope(args.anchorData, args.anchorSize, args.resultData, args.resultSize);
        say("return envelope %s t=%llu", waiting ? "found" : "not there", nowMs());
        return waiting;
    }

    Returned collect() override
    {
        Returned returned;
        if (!m_getResult) {
            say("GetResultByPostApp isn't exported, so no post is confirmed");
            return returned;
        }
        returned.read = true;
        returned.result = m_getResult();
        say("GetResultByPostApp answered 0x%08X, %s", returned.result, olvReturnName(returned.result));
        if (!m_getResultWithPost || !m_getPostId) {
            say("the uploaded post's getters aren't exported, so no post is confirmed");
            return returned;
        }
        auto* uploaded = static_cast<uint8_t*>(memalign(64, kUploadedPostBytes));
        if (!uploaded) {
            say("no memory for the uploaded post, so no post is confirmed");
            return returned;
        }
        memset(uploaded, 0, kUploadedPostBytes);
        uint32_t again = m_getResultWithPost(uploaded);
        if (again != returned.result)
            say("GetResultWithUploadedPostDataByPostApp answered 0x%08X", again);
        returned.postId = olvPostId(m_getPostId(uploaded));
        free(uploaded);
        say("the uploaded post %s a post id", returned.postId.empty() ? "has no" : "has");
        return returned;
    }

    Reply open(uint64_t titleId, uint32_t accessKey, uint32_t communityId, const Extras& extras) override
    {
        if (!load())
            return { Outcome::Failed, "library" };
        if (canceled())
            return exitCanceled();
        say("open begin t=%llu setupReady=%u", nowMs(), static_cast<unsigned>(olvProcess().setup.ready()));
        bool ready = setUp(titleId, accessKey);
        if (canceled())
            return exitCanceled();
        if (!ready)
            return { Outcome::Failed, "init" };
        if (!m_constructPortal || !m_setPortalCommunity || !m_startPortal) {
            say("the library has no portal call");
            return { Outcome::Failed, "library" };
        }
        if (extras.has(Field::PostId) && !m_setPortalPostId)
            return unsupported(fieldBit(Field::PostId));

        auto* param = static_cast<uint8_t*>(memalign(32, kParamBytes));
        if (!param) {
            say("no memory for the portal's parameter");
            return { Outcome::Failed, "screen" };
        }
        memset(param, 0, kParamBytes);
        if (canceled()) {
            free(param);
            return exitCanceled();
        }
        m_constructPortal(param);
        m_setPortalCommunity(param, communityId);
        if (extras.has(Field::PostId)) {
            if (canceled()) {
                free(param);
                return exitCanceled();
            }
            uint32_t code = m_setPortalPostId(param, extras.postId.c_str());
            say("postId answered 0x%08X", code);
            if (!olvSucceeded(code)) {
                free(param);
                return unsupported(fieldBit(Field::PostId));
            }
        }
        if (canceled()) {
            free(param);
            return exitCanceled();
        }
        say("opening the portal, extras %s", extras.given ? fieldList(extras.given).c_str() : "none");
        unsigned long long start = nowMs();
        say("step StartPortalApp begin t=%llu", start);
        auto code = static_cast<uint32_t>(m_startPortal(param));
        say("step StartPortalApp end t=%llu dt=%llu rc=0x%08X", nowMs(), nowMs() - start, code);
        free(param);
        say("the portal answered 0x%08X", code);
        Reply reply { Outcome::Failed, "screen" };
        if (code == kOk || code == kRoseOk)
            reply = { Outcome::Opened, "" };
        reply.passed = extras.given;
        return reply;
    }

    const Jump* jump(uint64_t titleId, uint32_t accessKey) override
    {
        if (startupJump().empty() || !load())
            return nullptr;
        if (!setUp(titleId, accessKey))
            return nullptr;
        OlvProcess& process = olvProcess();
        return process.jumpRead ? &process.jump : nullptr;
    }

private:
    Reply exitCanceled()
    {
        say("stopped before the screen, nothing more goes to the library");
        return { Outcome::Canceled, "" };
    }

    Reply refusedField(Field field)
    {
        Reply reply { Outcome::Refused, refusalName(Refusal::Field) };
        reply.field = fieldSpec(field).name;
        return reply;
    }

    Reply unsupported(uint32_t fields)
    {
        std::string names = fieldList(fields);
        say("the library can't take %s, so nothing is sent", names.c_str());
        Reply reply { Outcome::Refused, refusalName(Refusal::Unsupported) };
        reply.field = names.substr(0, names.find(','));
        reply.unsupported = fields;
        return reply;
    }

    bool load()
    {
        if (m_library)
            return true;
        sayOlvSource();
        // With the launch import the loader already has the library, and this answers its handle.
        OSDynLoad_Error acquired = OSDynLoad_Acquire("nn_olv.rpl", &m_library);
        if (acquired != OS_DYNLOAD_OK) {
            m_library = nullptr;
            say("nn_olv.rpl didn't load, error %d", static_cast<int>(acquired));
            return false;
        }
        return true;
    }

    // The loaded library's data and read-only ranges, searched for the host names.
    bool scanLibrary(HostScan& scan)
    {
        int32_t count = OSDynLoad_GetNumberOfRPLs();
        if (count <= 0)
            return false;
        uint32_t want = static_cast<uint32_t>(count) < 64 ? static_cast<uint32_t>(count) : 64;
        std::vector<OSDynLoad_NotifyData> infos(want);
        if (!OSDynLoad_GetRPLInfo(0, want, infos.data()))
            return false;
        bool found = false;
        for (uint32_t i = 0; i < want; ++i) {
            if (!infos[i].name || !endsWith(infos[i].name, "nn_olv.rpl"))
                continue;
            found = true;
            const struct { uint32_t address; uint32_t size; } ranges[] = {
                { infos[i].dataAddr, infos[i].dataSize },
                { infos[i].readAddr, infos[i].readSize },
            };
            for (auto& range : ranges) {
                if (!range.address || !range.size)
                    continue;
                uint32_t size = range.size < kMaxRangeBytes ? range.size : kMaxRangeBytes;
                HostScan part = scanDiscoveryHosts(reinterpret_cast<const uint8_t*>(range.address), size);
                scan.add(part);
            }
        }
        return found;
    }

    template <typename Function>
    bool find(const char* symbol, Function& out, bool required = true)
    {
        void* address = nullptr;
        OSDynLoad_FindExport(m_library, OS_DYNLOAD_EXPORT_FUNC, symbol, &address);
        out = reinterpret_cast<Function>(address);
        if (!out && required)
            say("export missing: %s", symbol);
        return out != nullptr;
    }

    // This backend's exports, then the process's setup: run here when nobody ran it yet, waited for
    // when another thread is running it, and refused when it went with another title id or key.
    bool setUp(uint64_t titleId, uint32_t accessKey)
    {
        if (!m_resolved)
            m_resolved = resolve();
        if (!m_resolved)
            return false;
        OlvProcess& process = olvProcess();
        if (!process.setup.ensure([&] { return initialize(titleId, accessKey); }, [this] { return canceled(); }))
            return false;
        if (process.titleId != titleId || process.accessKey != accessKey) {
            say("the library was set up for another title id or access key; nothing will post");
            return false;
        }
        return true;
    }

    // Looks every export up. False when a required one is missing.
    bool resolve()
    {
        bool found = true;
        found &= find("Initialize__Q2_2nn3olvFPCQ3_2nn3olv15InitializeParam", m_initialize);
        found &= find("__ct__Q3_2nn3olv28UploadPostDataByPostAppParamFv", m_setters.construct);
        found &= find("SetWork__Q3_2nn3olv28UploadPostDataByPostAppParamFPUcUi", m_setters.setWork);
        found &= find("SetBodyText__Q3_2nn3olv15UploadParamBaseFPCw", m_setters.setBody);
        found &= find("SetCommunityId__Q3_2nn3olv19UploadPostDataParamFUi", m_setters.setCommunity);
        found &= find("UploadPostDataByPostApp__Q2_2nn3olvFPCQ3_2nn3olv28UploadPostDataByPostAppParam", m_setters.upload);
        // The optional ones. A post that needs a missing one is refused; one that doesn't still goes.
        find("SetBodyTextMaxLength__Q3_2nn3olv28UploadPostDataByPostAppParamFUi", m_setters.setBodyMax, false);
        find("SetTopicTag__Q3_2nn3olv15UploadParamBaseFPCw", m_setters.setTopic, false);
        if (!find("SetSearchKey__Q3_2nn3olv19UploadPostDataParamFPCwUc", m_setters.setSearchKey, false))
            find("SetSearchKey__Q3_2nn3olv15UploadParamBaseFPCwUc", m_setters.setSearchKey, false);
        find("SetFlags__Q3_2nn3olv28UploadPostDataByPostAppParamFUi", m_setters.setFlags, false);
        // The extras' setters and the portal. A missing one refuses only the call that needs it.
        find("SetFeeling__Q3_2nn3olv15UploadParamBaseFQ3_2nn3olv7Feeling", m_setters.setFeeling, false);
        if (!find("SetExternalUrl__Q3_2nn3olv15UploadParamBaseFPCc", m_setters.setUrl, false))
            find("SetExternalUrl__Q3_2nn3olv19UploadPostDataParamFPCc", m_setters.setUrl, false);
        find("SetAppData__Q3_2nn3olv15UploadParamBaseFPCUcUi", m_setters.setAppData, false);
        find("SetExternalImageData__Q3_2nn3olv15UploadParamBaseFPCUcUi", m_setters.setImage, false);
        find("SetExternalImageData__Q3_2nn3olv15UploadParamBaseFPCUcUiT1T2", m_setters.setImagePair, false);
        find("SetBodyMemo__Q3_2nn3olv15UploadParamBaseFPCUcUi", m_setters.setMemo, false);
        find("AddStampData__Q3_2nn3olv28UploadPostDataByPostAppParamFPCUcUi", m_setters.addStamp, false);
        find("__ct__Q3_2nn3olv19StartPortalAppParamFv", m_constructPortal, false);
        find("SetCommunityId__Q3_2nn3olv19StartPortalAppParamFUi", m_setPortalCommunity, false);
        find("SetPostId__Q3_2nn3olv19StartPortalAppParamFPCc", m_setPortalPostId, false);
        find("StartPortalApp__Q2_2nn3olvFPCQ3_2nn3olv19StartPortalAppParam", m_startPortal, false);
        // The post screen's answer. Without them a post can still go, but none is confirmed.
        find("GetResultByPostApp__Q2_2nn3olvFv", m_getResult, false);
        find("GetResultWithUploadedPostDataByPostApp__Q2_2nn3olvFPQ3_2nn3olv16UploadedPostData", m_getResultWithPost, false);
        find("GetPostId__Q3_2nn3olv16UploadedPostDataCFv", m_getPostId, false);
        // The jump's. Without them the library is set up the ordinary way and no jump is read.
        find("Initialize__Q2_2nn3olvFPQ3_2nn3olv12MainAppParamPCQ3_2nn3olv15InitializeParam", m_initializeJump, false);
        find("__ct__Q3_2nn3olv12MainAppParamFv", m_constructMainApp, false);
        find("TestFlags__Q3_2nn3olv12MainAppParamCFUi", m_jumpGetters.testFlags, false);
        find("GetCommunityId__Q3_2nn3olv12MainAppParamCFv", m_jumpGetters.getCommunityId, false);
        find("GetPostId__Q3_2nn3olv12MainAppParamCFv", m_jumpGetters.getPostId, false);
        find("GetAppData__Q3_2nn3olv12MainAppParamCFPUcPUiUi", m_jumpGetters.getAppData, false);
        return found;
    }

    // The services, the title and nn::olv::Initialize. Only ever on one thread at a time, through
    // OlvProcess's Setup.
    bool initialize(uint64_t titleId, uint32_t accessKey)
    {
        OlvProcess& process = olvProcess();
        if (!process.servicesStarted) {
            say("starting the account, SSL and title services for the library");
            unsigned long long start = nowMs();
            say("service ACP begin t=%llu", start);
            ACPInitialize();
            say("service ACP end dt=%llu", nowMs() - start);
            start = nowMs();
            say("service ACT begin t=%llu", start);
            nn::act::Initialize();
            say("service ACT end dt=%llu", nowMs() - start);
            start = nowMs();
            say("service NSSL begin t=%llu", start);
            NSSLInit();
            say("service NSSL end dt=%llu", nowMs() - start);
            process.servicesStarted = true;
        }

        MCPTitleListType title { };
        title.titleId = titleId;
        strncpy(title.path, "/vol", sizeof(title.path) - 1);
        unsigned long long titleStart = nowMs();
        say("ACPAssignTitlePatch begin t=%llu", titleStart);
        auto assigned = static_cast<uint32_t>(ACPAssignTitlePatch(&title));
        say("ACPAssignTitlePatch end dt=%llu rc=0x%08X", nowMs() - titleStart, assigned);

        // The access key is the app's meta.xml's, so read it back and compare it with the Config's.
        auto* meta = static_cast<ACPMetaXml*>(memalign(64, sizeof(ACPMetaXml)));
        if (!meta) {
            say("no memory for the title's meta");
            return false;
        }
        memset(meta, 0, sizeof(ACPMetaXml));
        unsigned long long metaStart = nowMs();
        auto metaResult = static_cast<uint32_t>(ACPGetTitleMetaXml(titleId, meta));
        say("ACPGetTitleMetaXml end dt=%llu rc=0x%08X", nowMs() - metaStart, metaResult);
        uint32_t metaKey = meta->olv_accesskey;
        free(meta);
        if (metaResult) {
            say("the title's meta didn't read, 0x%08X; nothing will post", metaResult);
            return false;
        }
        if (metaKey != accessKey) {
            say("the access key in the app's meta differs from the Config's; nothing will post");
            return false;
        }

        // One buffer for every try, so a retry after a failed Initialize doesn't take another.
        if (!process.work)
            process.work = static_cast<uint8_t*>(memalign(32, kWorkBytes));
        if (!process.work) {
            say("no memory for the library's work buffer");
            return false;
        }
        if (canceled())
            return false;
        memset(process.work, 0, kWorkBytes);
        InitParam param { };
        param.work = process.work;
        param.workSize = kWorkBytes;
        uint32_t code;
        bool withJump = jumpReady();
        if (withJump) {
            // Only once: a retry after it failed takes the ordinary call.
            process.jumpTried = true;
            // The payload itself, not the standard arguments. Flags stay 0, since the call refuses
            // flag 1 with a payload.
            param.sysArgs = const_cast<uint8_t*>(startupJump().data());
            param.sysArgsSize = kOlvJumpBytes;
            say("nn::olv::Initialize with the app jump, try %u", process.setup.tries());
        } else
            say("nn::olv::Initialize, try %u", process.setup.tries());
        unsigned long long start = nowMs();
        say("Initialize begin t=%llu jump=%u", start, static_cast<unsigned>(withJump));
        // The library keeps the work buffer for the life of the process, so it isn't freed.
        if (withJump)
            code = static_cast<uint32_t>(m_initializeJump(process.mainApp, &param));
        else
            code = static_cast<uint32_t>(m_initialize(&param));
        say("Initialize end t=%llu dt=%llu rc=0x%08X abort=%u", nowMs(), nowMs() - start, code, static_cast<unsigned>(canceled()));
        say("nn::olv::Initialize answered 0x%08X", code);
        if (code != kOk && code != kRoseOk)
            return false;
        if (withJump) {
            JumpCheck check = readOlvJump(process.mainApp, m_jumpGetters, process.jump);
            process.jumpRead = check == JumpCheck::Ok;
            say("the app jump read: %s", jumpCheckWord(check));
        }
        process.titleId = titleId;
        process.accessKey = accessKey;
        if (OSDynLoad_Acquire("nn_olv.rpl", &process.library) != OS_DYNLOAD_OK)
            process.library = nullptr;
        return true;
    }

    // Whether this Initialize goes with the jump, and its MainAppParam is made. Zeroed before its
    // constructor, which leaves the flags word alone.
    bool jumpReady()
    {
        OlvProcess& process = olvProcess();
        if (process.jumpTried || startupJump().empty())
            return false;
        if (!m_initializeJump || !m_constructMainApp || !olvJumpGettersFound(m_jumpGetters)) {
            process.jumpTried = true;
            say("the app jump isn't read: %s", jumpCheckWord(JumpCheck::Library));
            return false;
        }
        if (!process.mainApp)
            process.mainApp = static_cast<uint8_t*>(memalign(64, kOlvMainAppParamBytes));
        if (!process.mainApp) {
            say("no memory for the app jump's parameter");
            return false;
        }
        memset(process.mainApp, 0, kOlvMainAppParamBytes);
        m_constructMainApp(process.mainApp);
        return true;
    }

    OSDynLoad_Module m_library { };
    bool m_resolved { false };
    int32_t (*m_initialize)(const InitParam*) { nullptr };
    OlvSetters m_setters;
    void (*m_constructPortal)(void*) { nullptr };
    void (*m_setPortalCommunity)(void*, uint32_t) { nullptr };
    uint32_t (*m_setPortalPostId)(void*, const char*) { nullptr };
    int32_t (*m_startPortal)(const void*) { nullptr };
    uint32_t (*m_getResult)() { nullptr };
    uint32_t (*m_getResultWithPost)(void*) { nullptr };
    const char* (*m_getPostId)(const void*) { nullptr };
    int32_t (*m_initializeJump)(void*, const InitParam*) { nullptr };
    void (*m_constructMainApp)(void*) { nullptr };
    OlvJumpGetters m_jumpGetters;
};

} // namespace

std::unique_ptr<Backend> olvBackend()
{
    startupJump();
    watchForeground();
    return std::make_unique<OlvBackend>();
}

} // namespace Community
} // namespace Biscotti
