// Mac and CI checks for CommunityPlatform.h: the capture permission helpers against a stand-in for
// coreinit's permission word, the title context through a stand-in title adapter, the declared
// title's match, and the revival a host scan points at. The title ids and access keys are made up.

#define BISCOTTI_COMMUNITY_TITLE_ID 0x0005000010ABCDEFull
#define BISCOTTI_COMMUNITY_ACCESS_KEY 0x1234ABCDu

#include "CommunityPlatform.h"
#include "HomebrewCommunity.h"

#include <cstdio>
#include <cstring>
#include <string>

using namespace Biscotti;
using namespace Biscotti::Community;
static int failures;

static bool check(bool ok, const char* name, const std::string& detail = { })
{
    printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, detail.empty() ? "" : ": ", detail.c_str());
    if (!ok)
        ++failures;
    return ok;
}

// coreinit's word: 0x100 for the TV, 0x200 for the GamePad. The setters answer the previous
// conjunction the way coreinit's do.
static uint32_t word;
static int getCalls;

static uint32_t bothSet()
{
    return (word & 0x300) == 0x300;
}

static uint32_t fakeSet(uint32_t both)
{
    uint32_t before = bothSet();
    word = both ? (word | 0x300) : (word & ~0x300u);
    return before;
}

static uint32_t fakeSetEx(uint32_t tv, uint32_t gamepad)
{
    uint32_t before = bothSet();
    word = (word & ~0x300u) | (tv ? 0x100 : 0) | (gamepad ? 0x200 : 0);
    return before;
}

static void fakeGetEx(uint32_t* tv, uint32_t* gamepad)
{
    ++getCalls;
    *tv = (word & 0x100) != 0;
    *gamepad = (word & 0x200) != 0;
}

// A getter that writes one byte per screen, so the helper's nonzero test is what reads it.
static void fakeGetExBytes(uint32_t* tv, uint32_t* gamepad)
{
    reinterpret_cast<uint8_t*>(tv)[0] = (word & 0x100) != 0;
    reinterpret_cast<uint8_t*>(gamepad)[0] = (word & 0x200) != 0;
}

// A setter that ignores its argument, so the read back is the only truth.
static uint32_t stuckSet(uint32_t)
{
    return 0;
}

static CaptureCalls fakes()
{
    CaptureCalls calls;
    calls.set = fakeSet;
    calls.setEx = fakeSetEx;
    calls.getEx = fakeGetEx;
    return calls;
}

static void testCapture()
{
    CaptureCalls calls = fakes();
    word = 0x4;
    auto on = setCapturePermission(calls, true);
    check(on.changed && on.readBack && on.effective.tv && on.effective.gamepad, "the plain setter sets both screens");
    check(!on.bothBefore, "its return is the state before, both off");
    check(word == 0x304, "other bits in the word stay", std::to_string(word));
    auto again = setCapturePermission(calls, true);
    check(again.bothBefore && again.effective.tv && again.effective.gamepad, "a second call says both were already set");
    auto off = setCapturePermission(calls, false);
    check(off.bothBefore && !off.effective.tv && !off.effective.gamepad, "zero clears both, and a true return is no failure");
    check(std::string(captureLabel(off)) == "none", "the label for none");

    auto tv = setCapturePermission(calls, CapturePermission { true, false });
    check(tv.changed && tv.effective.tv && !tv.effective.gamepad && word == 0x104, "Ex sets the TV alone, 0x100");
    check(!tv.bothBefore, "Ex answers the state before");
    check(std::string(captureLabel(tv)) == "tv", "the label for the TV");
    auto pad = setCapturePermission(calls, CapturePermission { false, true });
    check(!pad.effective.tv && pad.effective.gamepad && word == 0x204, "Ex sets the GamePad alone, 0x200");
    check(!pad.bothBefore, "one screen set isn't both");
    auto both = setCapturePermission(calls, CapturePermission { true, true });
    check(both.effective.tv && both.effective.gamepad && std::string(captureLabel(both)) == "tv+gamepad", "Ex sets both");
    auto partly = setCapturePermission(calls, CapturePermission { true, false });
    check(partly.bothBefore && partly.effective.tv && !partly.effective.gamepad, "Ex clears the GamePad and says both were set");

    CaptureCalls bytes = fakes();
    bytes.getEx = fakeGetExBytes;
    word = 0x200;
    auto byteRead = setCapturePermission(bytes, CapturePermission { true, false });
    check(byteRead.effective.tv && !byteRead.effective.gamepad, "a getter that writes bytes reads the same");

    CaptureCalls stuck = fakes();
    stuck.set = stuckSet;
    word = 0;
    auto ignored = setCapturePermission(stuck, true);
    check(ignored.changed && !ignored.effective.tv && !ignored.effective.gamepad, "the effective state is read back, not assumed");

    CaptureCalls noGetter = fakes();
    noGetter.getEx = nullptr;
    auto blind = setCapturePermission(noGetter, true);
    check(blind.changed && !blind.readBack && std::string(captureLabel(blind)) == "unknown", "no Ex getter, no claim about the state");

    CaptureCalls none;
    getCalls = 0;
    auto missing = setCapturePermission(none, CapturePermission { true, true });
    check(!missing.changed && !missing.readBack && getCalls == 0, "no exports, nothing called");

    CaptureCalls noSetter = fakes();
    noSetter.set = nullptr;
    word = 0x300;
    auto readOnly = setCapturePermission(noSetter, false);
    check(!readOnly.changed && readOnly.readBack && readOnly.effective.tv, "a missing setter still reads back what is set");
}

static uint64_t fakeTitleId;
static int32_t fakeMetaResult;
static uint32_t fakeKey;
static int metaCalls;

static uint64_t fakeTitle()
{
    return fakeTitleId;
}

static int32_t fakeAccessKey(uint64_t titleId, uint32_t* key)
{
    ++metaCalls;
    if (titleId != fakeTitleId)
        return -2;
    if (!fakeMetaResult)
        *key = fakeKey;
    return fakeMetaResult;
}

static TitleCalls titleFakes()
{
    TitleCalls calls;
    calls.titleId = fakeTitle;
    calls.accessKey = fakeAccessKey;
    return calls;
}

static void testTitle()
{
    constexpr DeclaredTitle declared = declaredTitle();
    check(declared.declared && declared.titleId == 0x0005000010ABCDEFull && declared.accessKey == 0x1234ABCDu, "the build's macros make the declared title");
    DeclaredTitle undeclared;

    fakeTitleId = 0x0005000010ABCDEFull;
    fakeKey = 0x1234ABCDu;
    fakeMetaResult = 0;
    auto context = readTitleContext(titleFakes());
    check(context.metaRead && context.titleId == fakeTitleId && context.accessKey == fakeKey, "the title context reads back");
    check(titleMatch(declared, context) == TitleMatch::Matches, "it matches the declaration");
    check(titleMatch(undeclared, context) == TitleMatch::NotDeclared, "nothing declared, nothing compared");

    fakeKey = 0x0BADF00Du;
    check(titleMatch(declared, readTitleContext(titleFakes())) == TitleMatch::AccessKeyDiffers, "another access key");
    fakeTitleId = 0x0005000010FEDCBAull;
    check(titleMatch(declared, readTitleContext(titleFakes())) == TitleMatch::TitleDiffers, "another title");

    fakeTitleId = 0x0005000010ABCDEFull;
    fakeMetaResult = static_cast<int32_t>(0xA0A00000u);
    auto failed = readTitleContext(titleFakes());
    check(!failed.metaRead && !failed.accessKey && failed.metaResult == static_cast<int32_t>(0xA0A00000u), "a failed meta read is kept, with no key");
    check(titleMatch(declared, failed) == TitleMatch::Unread, "a failed read isn't a mismatch");

    fakeTitleId = 0;
    metaCalls = 0;
    auto noTitle = readTitleContext(titleFakes());
    check(!noTitle.metaRead && metaCalls == 0 && titleMatch(declared, noTitle) == TitleMatch::Unread, "no title id, no meta read");
    check(!readTitleContext(TitleCalls { }).metaRead, "no adapter, nothing read");

    fakeTitleId = 0x0005000010ABCDEFull;
    fakeKey = 0x1234ABCDu;
    fakeMetaResult = 0;
    auto own = Present::ownTitle(titleFakes(), declared);
    check(own.titleId == fakeTitleId && own.accessKey == fakeKey && own.match == TitleMatch::Matches, "ownTitle carries the read back");
    check(own.note == "the meta has an access key, the running title matches the build's", "ownTitle's note", own.note);
    check(own.note.find("1234") == std::string::npos && own.note.find("ABCD") == std::string::npos, "the note carries no key");
    auto config = Present::homebrewCommunityConfig(own.titleId, own.accessKey, nullptr, [](const char*) -> const char* { return nullptr; });
    check(config.titleId == fakeTitleId && config.accessKey == fakeKey, "the Config takes the same pair");
    fakeMetaResult = 7;
    auto unread = Present::ownTitle(titleFakes(), undeclared);
    check(unread.note == "the meta didn't read, 0x00000007, the build declares no title", "ownTitle's note on a failed read", unread.note);
}

static HostScan scanOf(const char* text)
{
    return scanDiscoveryHosts(reinterpret_cast<const uint8_t*>(text), strlen(text) + 1);
}

static void testRevival()
{
    struct Case {
        const char* data;
        bool conclusive;
        Revival revival;
        const char* name;
    } cases[] = {
        { "xx discovery.olv.nintendo.net", true, Revival::None, "Nintendo's host is no revival" },
        { "https://disc.protarium.lol/v1", true, Revival::Protaverse, "Protarium's old host is Protaverse" },
        { "https://disc.protarium.online/v1/endpoint", true, Revival::Protaverse, "Protarium's new host is Protaverse" },
        { "disc.protarium.lol disc.protarium.online", true, Revival::Protaverse, "Protarium's two hosts are one revival" },
        { "discovery.olv.pretendo.cc", true, Revival::Juxt, "Pretendo's host is Juxt" },
        { "disco.olv.projectrose.cafe", true, Revival::Roseverse, "Rose's host is Roseverse" },
        { "no host here", false, Revival::None, "no host is inconclusive" },
        { "discovery.olv.pretendo.cc disco.olv.projectrose.cafe", false, Revival::None, "two hosts are inconclusive" },
        { "discovery.olv.nintendo.net disc.protarium.lol", false, Revival::None, "Nintendo's and a revival's are inconclusive" },
        { "discovery.olv.nintendo.net disc.protarium.online", false, Revival::None, "Nintendo's and Protarium's new one are inconclusive" },
        { "disc.protarium.online discovery.olv.pretendo.cc", false, Revival::None, "Protarium's and Juxt's are mixed" },
        { "disc.protarium.lol disc.protarium.online disco.olv.projectrose.cafe", false, Revival::None, "Protarium's two and Rose's are mixed" },
        { "xdisc.protarium.lol", false, Revival::None, "the tail of a longer name isn't a host" },
        { "xdisc.protarium.online", false, Revival::None, "the tail of a longer name isn't the new host" },
        { "disc.protarium.online.example", false, Revival::None, "a longer name isn't the new host" },
    };
    for (auto& one : cases) {
        auto detection = revivalFromScan(scanOf(one.data));
        check(detection.conclusive == one.conclusive && detection.revival == one.revival, one.name);
    }
    HostScan twice = scanOf("disc.protarium.lol disc.protarium.lol");
    check(revivalFromScan(twice).revival == Revival::Protaverse, "the same host twice is still one");
    HostScan merged = scanOf("disc.protarium.lol");
    merged.add(scanOf("disco.olv.projectrose.cafe"));
    check(!revivalFromScan(merged).conclusive, "hosts from two ranges are mixed");
    HostScan spellings = scanOf("disc.protarium.online");
    spellings.add(scanOf("disc.protarium.lol"));
    check(revivalFromScan(spellings).revival == Revival::Protaverse, "Protarium's two hosts from two ranges are one revival");
    check(!revivalFromScan(HostScan { }).conclusive, "an empty scan is inconclusive");
    const char cut[] = "disc.protarium.lo";
    check(!revivalFromScan(scanDiscoveryHosts(reinterpret_cast<const uint8_t*>(cut), sizeof(cut) - 1)).conclusive, "a host cut off by the range isn't one");
    const char cutNew[] = "disc.protarium.online";
    check(!revivalFromScan(scanDiscoveryHosts(reinterpret_cast<const uint8_t*>(cutNew), sizeof(cutNew) - 1)).conclusive, "the new host cut off by the range isn't one");
}

int main()
{
    testCapture();
    testTitle();
    testRevival();
    if (failures)
        printf("%d failed\n", failures);
    else
        printf("all passed\n");
    return failures ? 1 : 0;
}
