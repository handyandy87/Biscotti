/*
 * Community: opens the console's own Miiverse post screen for an app, prefilled, or its portal on a
 * community, and reports what came of it. A call runs on a thread of its own. Opening the post
 * screen only sends the switch request; the answer is what the screen hands back once the app has
 * the foreground again, and only a result of 0 with the new post's id counts as posted. Plain C++
 * around a Backend, so the Mac and CI run every rule against a fake one.
 * window.wiiu.community is the page's side of it, and a native app can use Service as it is.
 *
 * What it refuses: text, topic or search key that are too long or not UTF-8, a second post or open
 * while one is out anywhere in the process, a post less than Limits::gapMs after the last one that
 * reached the post screen, a console whose Miiverse
 * library points at no revival, an app that gave no community for the revival that's there, and a
 * spoiler when the library has no way to set the spoiler flag. Extras, the fields beyond the text, are
 * refused when the call can't take them, they're past their cap or malformed, they have no console
 * proof and the page didn't turn on their unproven flag, or the library can't set them.
 * There is no default community, title id or access key: Config comes from the app, and what it
 * leaves out is a refusal, so nothing reaches the post screen by accident.
 *
 * What it never touches: tokens, accounts, passwords or the files a revival keeps them in. The
 * library gets its token on its own inside the process. Nothing here reads, logs or stores one, and
 * logs carry the result, the revival and the text length, never the text, a community id or a key.
 *
 * Provisional.
 */

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "CommunityFormat.h"
#include "CommunityJpeg.h"

namespace Biscotti {
namespace Community {

// window.wiiu.community.version and capabilities.community.version. Goes up when what post() takes
// or what it answers changes, or a member is added.
constexpr int kVersion = 4;

struct Limits {
    // Between the end of one post that reached the post screen, whatever came back, and the next call.
    unsigned gapMs { 60000 };
    // In UTF-16 units, which is what the post screen counts. The library takes up to 255 text units
    // once its maximum is raised, and rejects a longer topic or search key rather than cutting it.
    size_t maxText { 200 };
    size_t maxTopic { 50 };
    size_t maxSearchKey { 50 };
    // Answers waiting for takeResults(). A call past that many is answered 0 and never queued.
    size_t maxWaiting { 32 };
    // How long pending() can stay true for one call.
    unsigned pendingMs { 20000 };
};

enum class Revival {
    None,
    Protaverse,
    Juxt,
    Roseverse,
};
// "", "protaverse", "juxt" or "roseverse".
const char* revivalName(Revival);

// One revival's community, which the app gets from whoever runs the revival. Id 0 is not set.
struct Target {
    uint32_t communityId { 0 };
    // What the page shows. Not sent anywhere.
    std::string name;
};

// What identifies the app to the revivals, and where it posts on each. Empty is "not set": the
// title id and access key are the app's own pair, never another app's.
struct Config {
    uint64_t titleId { 0 };
    uint32_t accessKey { 0 };
    Target roseverse;
    Target juxt;
    Target protaverse;

    const Target& target(Revival) const;
    // The title id and access key are set and at least one revival has a community.
    bool usable() const;
};

// Config from the environment, with every value that isn't there left empty. Names:
// WEBKIT_COMMUNITY_TITLE_ID and WEBKIT_COMMUNITY_ACCESS_KEY in hex, WEBKIT_COMMUNITY_ID_ROSEVERSE,
// _JUXT and _PROTAVERSE as decimal numbers from 1 to 4294967294, and WEBKIT_COMMUNITY_NAME_ROSEVERSE, _JUXT and
// _PROTAVERSE. A value that doesn't parse counts as not set. Overrides what `base` has, field by
// field.
Config configFromEnv(Config base = { });

// The fields a post or an open takes beyond the text, by the name the page uses for each.
enum class Field : unsigned {
    CommunityId,
    AppData,
    ExternalUrl,
    ExternalImage,
    ExternalBinary,
    PostId,
    Thumbnail,
    BodyMemo,
    Stamps,
    Feeling,
    SearchKeys,
};
// The upload parameter rejects 0xFFFFFFFF as a community id, so 0xFFFFFFFE is the highest one sent.
constexpr uint32_t kCommunityIdMax = 0xFFFFFFFEu;
constexpr unsigned kFieldCount = 11;
// The most raw RGBA bytes all of a post's stamps may add up to.
constexpr size_t kStampRawBudget = 262144;
constexpr uint32_t fieldBit(Field field) { return 1u << static_cast<unsigned>(field); }

enum class Call {
    Post,
    Open,
};

// One row of the field table. cap is in bytes, which for the ASCII fields is also UTF-16 units; 0
// for communityId. proven is false for a field with no console run behind it: the page has to turn
// on its unproven flag to pass it.
struct FieldSpec {
    Field field;
    const char* name;
    bool post;
    bool open;
    bool proven;
    size_t cap;
};
const FieldSpec& fieldSpec(Field);
// nullptr for a name that isn't a field.
const FieldSpec* findField(const std::string& name);
// "appData,externalUrl" for those two bits, in table order.
std::string fieldList(uint32_t bits);

// The two sizes Miiverse takes an 800x450 picture at, and how big the JPEG may be.
constexpr unsigned kImageWidth = 800;
constexpr unsigned kImageHeight = 450;
// externalImage is a JPEG of one of the three sizes the Post App takes (800x450, 400x240, 320x240)
// up to the field's cap, or an 800x450 PNG up to kPngCap that the service's thread turns into a JPEG
// before the backend sees it.
bool imageOk(const std::vector<uint8_t>& image, size_t jpegCap);
// The thumbnail that goes with an externalImage: a JPEG of the size buildScreenshotAttachments pairs
// with it, the two within the combined byte budget. A PNG main only gets its 171x96 size checked.
bool thumbnailPairOk(const std::vector<uint8_t>& image, const std::vector<uint8_t>& thumbnail);

// What a post or an open carries beyond the text. given has a bit per field the page passed and
// unproven a bit per field whose unproven flag it turned on.
struct Extras {
    struct Stamp {
        unsigned side { 0 };
        std::vector<uint8_t> rgba;
    };

    // 0 for the Config's community on the revival there.
    uint32_t communityId { 0 };
    std::vector<uint8_t> appData;
    std::string externalUrl;
    std::vector<uint8_t> externalImage;
    std::vector<uint8_t> externalBinary;
    std::string postId;
    // JPEG bytes, raw 320x120 RGBA, stamps as raw RGBA at their side, feeling 0 to 5 and up to
    // five UTF-8 search keys, as the page gave them.
    std::vector<uint8_t> thumbnail;
    std::vector<uint8_t> bodyMemo;
    std::vector<Stamp> stamps;
    unsigned feeling { 0 };
    std::vector<std::string> searchKeys;
    uint32_t given { 0 };
    uint32_t unproven { 0 };
    // A name the extras' text had that isn't a field or didn't parse. The call is refused by it.
    std::string badField;

    bool has(Field field) const { return given & fieldBit(field); }
};

// The page script's text for Extras: one "name=value" line per field, bytes as lowercase hex, and
// "unproven=" with a comma list of field names. Lists are comma separated: searchKeys are UTF-8 as
// hex and stamps are side:hex records. Each value's length is checked before it is decoded. False with `field` naming the line's field for a
// name that isn't a field, a field given twice, or a value that doesn't parse.
bool parseExtras(const std::string& text, Extras&, std::string& field);

struct Post {
    std::string text;
    std::string topic;
    std::string searchKey;
    // The post screen's spoiler flag.
    bool spoiler { false };
    Extras extras;
};

enum class Refusal {
    None,
    // Not UTF-8, or over Limits::maxText.
    Text,
    Topic,
    SearchKey,
    // Another post or open is out, from this service or another in the process.
    Busy,
    // Less than gapMs since the last post that reached the post screen.
    Gap,
    // The library points at no revival, or there is no library.
    Revival,
    // The Config has no community for the revival there, or no title id or access key.
    Community,
    // The post asks for the spoiler flag and the library can't set it. Never posted without it.
    Spoiler,
    // An extra the call doesn't take, past its cap, or malformed. The answer names it.
    Field,
    // An extra with no console proof whose unproven flag the page didn't turn on.
    Unproven,
    // An extra the library has no export for, or whose setter answered a failure. Never sent
    // without it.
    Unsupported,
};

// Refusal::None, or Field or Unproven with `field` set to the field's name. Checks the call takes
// each field given, the caps, the JPEG's header and size, the URL and post id's characters and the
// unproven flags. A nonempty scalarKey together with searchKeys is Field, named searchKeys, and a
// nonempty text together with bodyMemo is Field, named bodyMemo.
Refusal checkExtras(const Extras&, Call, std::string& field, const std::string& scalarKey = std::string(), const std::string& text = std::string());
const char* refusalName(Refusal);

enum class Outcome {
    // The post screen's switch request went. What came of the post is read back later (Returned).
    Launched,
    // The portal opened.
    Opened,
    // The library or the launch went wrong, before anything reached the post screen.
    Failed,
    // The backend can't post it as asked, before any screen opened. Doesn't count toward the gap.
    Refused,
    // The app began exiting, released the foreground or the Service is going, and the call stopped
    // before any screen was asked to open. The page reads it as "cancelled". Doesn't count toward
    // the gap.
    Canceled,
};

// What a Backend answers for a post.
struct Reply {
    Reply() = default;
    Reply(Outcome outcome_, std::string reason_)
        : outcome(outcome_)
        , reason(std::move(reason_))
    {
    }

    Outcome outcome { Outcome::Failed };
    // For Failed: "library", "init" or "screen". For Refused: a refusalName(). Empty otherwise.
    std::string reason;
    // For a refusal about one extra, its name.
    std::string field;
    // The extras the backend handed the library, and the ones the library refused.
    uint32_t passed { 0 };
    uint32_t unsupported { 0 };
};

// What the post screen handed back, read once after it returned.
struct Returned {
    // The library's result getter ran. False when it isn't exported.
    bool read { false };
    uint32_t result { 0 };
    // The uploaded post's id, empty when none came back.
    std::string postId;
};

// A post counts as posted only for a result of exactly 0 that carries a post id. 0 is also where the
// library's result starts, so 0 alone proves nothing. `previous` is the id the last confirmed post
// had: the same id again is that post's answer read a second time.
inline bool confirmsPost(const Returned& returned, const std::string& previous)
{
    return returned.read && returned.result == 0 && !returned.postId.empty() && returned.postId != previous;
}

// A Miiverse community's or post's jump into the app, copied out of the library once at startup. It
// holds no token and no host name.
struct Jump {
    // 1 for a community's jump, 2 for a post's.
    uint32_t launchFlag { 0 };
    uint32_t communityId { 0 };
    // Empty for a community's jump.
    std::string postId;
    // At most 1,024 bytes, empty when the jump has none.
    std::vector<uint8_t> appData;
};

// What the post reaches the console through. One thread calls it at a time.
class Backend {
public:
    virtual ~Backend() = default;
    // What post() and open() ask before each library call, set by the Service. Once it answers true
    // the call goes no further and answers Canceled.
    void setCanceled(std::function<bool()> canceled) { m_canceled = std::move(canceled); }
    bool canceled() const { return m_canceled && m_canceled(); }
    // "null", "fake" or "olv", for the log.
    virtual const char* name() const = 0;
    // The revival the Miiverse library points at, None for none. May load the library, so it runs on
    // the service's thread.
    virtual Revival revival() = 0;
    // Sets the library up ahead of the first post or open, with no screen and nothing on the page.
    // On the service's thread, after revival() found one. True once it's ready.
    virtual bool prepare(uint64_t, uint32_t) { return true; }
    // Fills the post in and sends the post screen's switch request: Launched once the request went,
    // Failed or Refused when nothing did. The call can return before the screen is up or after it
    // closed.
    virtual Reply post(uint64_t titleId, uint32_t accessKey, uint32_t communityId, const Post&) = 0;
    // The post screen's answer is waiting in the app's arguments. It may be an earlier post's.
    virtual bool returnWaiting() = 0;
    // Reads the answer once returnWaiting() is true. Called once per post that launched.
    virtual Returned collect() = 0;
    // Opens the Miiverse portal on the community, and returns once it's up or failed.
    virtual Reply open(uint64_t titleId, uint32_t accessKey, uint32_t communityId, const Extras&) = 0;
    // The jump the app was started with, kept for the process. Sets the library up when it isn't yet.
    // Null on an ordinary start and for a jump that didn't check.
    virtual const Jump* jump(uint64_t, uint32_t) { return nullptr; }

private:
    std::function<bool()> m_canceled;
};

// Finds no revival and posts nothing.
std::unique_ptr<Backend> nullBackend();

// Answers from a script, for tests, and on the console for a run that should reach everything but
// the Miiverse (WEBKIT_COMMUNITY_BACKEND=fake). What it saw is kept for the test to read.
//
// By default a post makes the whole trip inside post(): the app leaves and gets the foreground back
// (noteForeground), the answer waits, and post() says Launched. A post canceled() by the time its
// hold and delay end, which stand for the library's setup, answers Canceled with no trip. With setManualTrip(true) post() only
// launches, and the test drives the rest with noteForeground() and comeBack(), in any order.
class FakeBackend : public Backend {
public:
    const char* name() const override { return "fake"; }
    Revival revival() override;
    Reply post(uint64_t titleId, uint32_t accessKey, uint32_t communityId, const Post&) override;
    bool returnWaiting() override;
    Returned collect() override;
    Reply open(uint64_t titleId, uint32_t accessKey, uint32_t communityId, const Extras&) override;
    bool prepare(uint64_t titleId, uint32_t accessKey) override;

    // What it answers. Set before the service uses it.
    void setRevival(Revival);
    // The launch's answer, Launched by default. Failed or Refused is an answer before any launch.
    void setReply(Reply);
    // What the post screen hands back: 0 with a new post id each time by default.
    void setReturn(uint32_t result, bool withPostId = true);
    // The same post id for every post from now on.
    void setReturnPostId(std::string);
    void setManualTrip(bool);
    // The post screen's answer arrives in the app's arguments.
    void comeBack();
    // How long post() takes, with a real sleep.
    void setDelayMs(unsigned);
    // post() waits for release() before it answers. hold() waits where the library's setup would be,
    // before canceled() is asked; holdLaunch() waits after it, where the switch request would be.
    void hold(bool);
    void holdLaunch(bool);
    void release();
    // prepare() waits for releasePrepare() before it answers, or until canceled().
    void holdPrepare(bool);
    void releasePrepare();
    // What prepare() answers, true by default.
    void setPrepared(bool);
    // Whether it can set the spoiler flag, true by default. Without it a spoiler is refused.
    void setSpoilerFlag(bool);
    // The extras its library can't set, none by default. A post or open with one is refused.
    void setUnsupported(uint32_t fields);

    // What happened, for the test. posts() counts the calls to post() that started and opens() the
    // calls to open(). collects() counts the answers read.
    unsigned posts() const;
    unsigned opens() const;
    unsigned collects() const;
    Extras lastExtras() const;
    unsigned detections() const;
    // The calls to prepare() that started.
    unsigned prepares() const;
    bool waitForPrepares(unsigned count, unsigned timeoutMs);
    Post lastPost() const;
    uint64_t lastTitleId() const;
    uint32_t lastAccessKey() const;
    uint32_t lastCommunityId() const;
    // Waits up to timeoutMs for posts() to reach count.
    bool waitForPosts(unsigned count, unsigned timeoutMs);
    // Waits up to timeoutMs for count posts to get past canceled() to the switch request.
    bool waitForLaunches(unsigned count, unsigned timeoutMs);

private:
    // With m_lock held.
    Reply unsupportedReply(uint32_t refused);
    void arrive();

    mutable std::mutex m_lock;
    std::condition_variable m_changed;
    Revival m_revival { Revival::Roseverse };
    Reply m_reply { Outcome::Launched, "" };
    uint32_t m_returnResult { 0 };
    bool m_returnWithId { true };
    std::string m_returnPostId;
    bool m_manualTrip { false };
    // What sits in the app's arguments: nothing until the first answer, then the last one.
    bool m_waiting { false };
    Returned m_arrived;
    unsigned m_delayMs { 0 };
    bool m_hold { false };
    bool m_launchHold { false };
    bool m_spoilerFlag { true };
    uint32_t m_unsupported { 0 };
    unsigned m_posts { 0 };
    unsigned m_launches { 0 };
    unsigned m_opens { 0 };
    unsigned m_collects { 0 };
    Extras m_lastExtras;
    unsigned m_detections { 0 };
    bool m_prepareHold { false };
    bool m_prepared { true };
    unsigned m_prepares { 0 };
    Post m_lastPost;
    uint64_t m_lastTitleId { 0 };
    uint32_t m_lastAccessKey { 0 };
    uint32_t m_lastCommunityId { 0 };
};

// The console's Miiverse library (CommunityOlv.cpp) on the console, the null one elsewhere.
// WEBKIT_COMMUNITY_BACKEND=fake or =null picks one of those on either. Logs which it took.
std::unique_ptr<Backend> systemBackend();

// The app is exiting: ProcUI sent the exit message, or released the foreground for the shutdown. Any
// thread, and safe from a ProcUI callback. Every Service's call stops before its next library call
// and answers "cancelled", and a wait for the post screen's answer ends. Tests clear it with false.
void noteExiting(bool exiting = true);
bool exiting();

// The app's foreground, from ProcUI's release (false) and acquire (true). Any thread. It only counts
// and wakes the service that waits on it, so it's safe from a ProcUI callback. A post that reached
// the post screen is read back after an acquire that came once it was sent. A release also stops
// every post or open that hasn't reached UploadPostDataByPostApp or StartPortalApp yet, even when the
// acquire follows quickly: it answers "cancelled".
void noteForeground(bool acquired);
bool inForeground();

// The app is exiting: notes it as noteExiting() does, then waits up to waitMs for every Service's
// thread to finish. True when none is left. A thread still in a library call then stops at its next
// one. On the main thread, before the engine and ProcUI go, never inside a ProcUI callback.
bool drainWorkers(unsigned waitMs);

// One answer to one post() call.
struct Result {
    unsigned request { 0 };
    // "posted", "opened", "cancelled", "refused" or "failed". A post that reached the post screen and
    // came back without a confirmed post is "failed" with reason "screen". "cancelled" is a call the
    // app's exit, a HOME release or the Service going stopped before any screen was asked to open,
    // with reason "".
    std::string result;
    // For refused, refusalName(); for failed, Reply::reason; empty otherwise.
    std::string reason;
    // For a gap refusal, how long until a post would be taken. 0 otherwise.
    unsigned retryMs { 0 };
    // For a refusal about one extra, its name.
    std::string field;
    // The extras the library was handed, and the ones it refused, as fieldList() bits.
    uint32_t passed { 0 };
    uint32_t unsupported { 0 };
    // Not sent to the page. For a post that reached the post screen, "posted" or
    // "ended-without-post", empty otherwise; what the result getter answered, when it ran; and the
    // confirmed post's id.
    std::string outcome;
    bool hasRawResult { false };
    uint32_t rawResult { 0 };
    std::string postId;
};

// UTF-8 as UTF-16 units. False for anything that isn't well-formed UTF-8, with `out` emptied.
bool utf8ToUtf16(const std::string&, std::vector<uint16_t>& out);

// A one-time setup, run again on the next post until it succeeds, so a console that was offline at
// the first post isn't stuck with the failure. One run at a time across every thread that shares it:
// a caller that finds a run going waits for its answer instead of starting another, and leaves with
// false once `canceled` answers true.
class Setup {
public:
    // Runs setup unless it already succeeded. True once it has.
    template <typename Function>
    bool ensure(Function&& setup, const std::function<bool()>& canceled = { })
    {
        std::unique_lock<std::mutex> hold(m_lock);
        while (m_running) {
            if (canceled && canceled())
                return false;
            m_changed.wait_for(hold, std::chrono::milliseconds(kPollMs));
        }
        if (m_ok)
            return true;
        if (canceled && canceled())
            return false;
        m_running = true;
        ++m_tries;
        hold.unlock();
        bool ok = setup();
        hold.lock();
        m_running = false;
        m_ok = ok;
        m_changed.notify_all();
        return ok;
    }
    bool ready() const
    {
        std::lock_guard<std::mutex> hold(m_lock);
        return m_ok;
    }
    unsigned tries() const
    {
        std::lock_guard<std::mutex> hold(m_lock);
        return m_tries;
    }

private:
    // How often a waiting caller asks `canceled`.
    static constexpr unsigned kPollMs = 20;
    mutable std::mutex m_lock;
    std::condition_variable m_changed;
    bool m_running { false };
    bool m_ok { false };
    unsigned m_tries { 0 };
};

struct State;

// One post at a time, on a thread of its own. Calls come from one thread, the one that takes the
// results.
class Service {
public:
    using BackendFactory = std::function<std::unique_ptr<Backend>()>;
    using Clock = std::function<uint64_t()>;
    explicit Service(Config, Limits = { }, BackendFactory = systemBackend, Clock = { });
    // Stops waiting for a post screen that's out and lets the process take another. The screen
    // itself isn't closed, and its answer is dropped. A call in the library stops at its next
    // library call. While the app runs it waits for the thread however long that takes, so nothing
    // the thread uses is freed under it. Once the app is exiting it waits up to kStopMs more; a
    // thread still in a library call then is left to the process's end, with its stack, its buffers
    // and the backend kept.
    ~Service();
    static constexpr unsigned kStopMs = 1000;

    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;

    // Looks for the revival on the service's thread if it isn't known yet, then sets the library up
    // there (Backend::prepare) once, with no screen. Cheap to call again. A post or open asked for
    // meanwhile waits on the same thread for both.
    void prepare();
    // The revival as found so far, None until prepare() or a post has asked.
    Revival revival() const;
    // The app's name for the community the revival has, empty for none.
    std::string name() const;
    // The Config has what a post needs for some revival.
    bool configured() const { return m_config.usable(); }

    // Takes the post and answers its request number, counting from 1. The answer arrives from
    // takeResults(), a refusal too, never from inside this call. 0 when Limits::maxWaiting answers
    // are waiting already: the call is dropped, and the page's script answers it busy itself.
    unsigned post(const Post&);
    // Opens the portal on the extras' community, or the Config's for the revival there, the same
    // way. Shares post()'s one-at-a-time rule but not its gap.
    unsigned open(const Extras&);
    // Results since the last call, in order.
    std::vector<Result> takeResults();
    // A thread is working, or a result waits to be taken.
    bool active() const;
    // A post or open was taken and hasn't reached its screen yet: true from the call until the app
    // releases the foreground for the screen, the call is answered, or Limits::pendingMs passes,
    // whichever comes first. Any thread.
    bool pending() const;

    const Limits& limits() const { return m_limits; }
    // What turns a PNG externalImage into pixels, systemPngDecoder() unless set. Set before the first
    // post. Without one a PNG is refused as "field".
    void setPngDecoder(PngDecoder);
    // Called on the thread that calls post() and prepare(), after each one, so whoever takes the
    // results knows to start looking. It's called again for every post, refused or not.
    void setOnActive(std::function<void()> onActive) { m_onActive = std::move(onActive); }
    // Lines go to log from the engine's thread and the service's own, and from a thread ~Service
    // left running, so what log uses has to outlive the Service.
    void setLog(std::function<void(const std::string&)> log);

private:
    bool startThread();
    void join();
    unsigned submit(Call, const Post&);

    Config m_config;
    Limits m_limits;
    std::function<void()> m_onActive;
    std::shared_ptr<State> m_state;
    struct Thread;
    std::unique_ptr<Thread> m_thread;
    unsigned m_requests { 0 };
};

} // namespace Community
} // namespace Biscotti
