// Mac and CI checks for CommunityOlvJump: the anchor's name, the payload's checks on a made-up
// payload, and the jump read back through stand-ins for MainAppParam's getters that answer the way
// the library's do. The payload's token and hosts are made up.

#include "CommunityOlvJump.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace Biscotti::Community;
static int failures;

static bool check(bool ok, const char* name, const std::string& detail = { })
{
    printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, detail.empty() ? "" : ": ", detail.c_str());
    if (!ok)
        ++failures;
    return ok;
}

static const char kToken[] = "made-up-token-for-the-test";

static void putWord(std::vector<uint8_t>& payload, uint32_t at, uint32_t value)
{
    payload[at] = static_cast<uint8_t>(value >> 24);
    payload[at + 1] = static_cast<uint8_t>(value >> 16);
    payload[at + 2] = static_cast<uint8_t>(value >> 8);
    payload[at + 3] = static_cast<uint8_t>(value);
}

static void putText(std::vector<uint8_t>& payload, uint32_t at, const std::string& text)
{
    memcpy(payload.data() + at, text.data(), text.size());
}

// A payload the way StartMainApp lays it out: a post's jump when `postId` isn't empty, a community's
// otherwise.
static std::vector<uint8_t> payload(uint32_t communityId, const std::string& postId = { }, const std::vector<uint8_t>& appData = { })
{
    std::vector<uint8_t> out(kOlvJumpBytes, 0);
    putWord(out, kOlvJumpFlagsAt, postId.empty() ? kOlvJumpFromCommunity : kOlvJumpFromPost);
    putWord(out, kOlvJumpCommunityAt, communityId);
    putText(out, kOlvJumpTokenAt, kToken);
    putText(out, kOlvJumpAppDataAt, std::string(appData.begin(), appData.end()));
    putWord(out, kOlvJumpAppDataLengthAt, static_cast<uint32_t>(appData.size()));
    putText(out, kOlvJumpPostIdAt, postId);
    putText(out, kOlvJumpHostAt, "https://host.example.invalid/v1/endpoint");
    putText(out, kOlvJumpEndpointAt, "https://second.example.invalid/");
    return out;
}

static std::string word(JumpCheck check)
{
    return jumpCheckWord(check);
}

static void anchorName()
{
    check(olvAnchorNamed(kOlvJumpAnchor, sizeof(kOlvJumpAnchor), kOlvJumpAnchor), "anchor name with its 0");
    check(olvAnchorNamed(kOlvJumpAnchor, sizeof(kOlvJumpAnchor) - 1, kOlvJumpAnchor), "anchor name without its 0");
    check(!olvAnchorNamed(kOlvReturnAnchor, sizeof(kOlvReturnAnchor), kOlvJumpAnchor), "the post screen's anchor isn't the jump's");
    check(!olvAnchorNamed(kOlvJumpAnchor, sizeof(kOlvJumpAnchor), kOlvReturnAnchor), "the jump's anchor isn't the post screen's");
    char longer[64] = "olv_miiverse_to_main_anchorX";
    check(!olvAnchorNamed(longer, sizeof(kOlvJumpAnchor), kOlvJumpAnchor), "a name with no 0 where the anchor ends");
    check(!olvAnchorNamed(nullptr, 0, kOlvJumpAnchor), "no name");
    check(olvReturnEnvelope(kOlvReturnAnchor, sizeof(kOlvReturnAnchor), "x", 1), "the post screen's envelope still reads");
}

static void payloadChecks()
{
    check(checkOlvJump(payload(16).data(), kOlvJumpBytes) == JumpCheck::Ok, "a community's jump checks");
    check(checkOlvJump(payload(16, "AYMHAAACAAADVHjpnXCyhQ").data(), kOlvJumpBytes) == JumpCheck::Ok, "a post's jump checks");
    check(checkOlvJump(payload(16, { }, std::vector<uint8_t>(1024, 7)).data(), kOlvJumpBytes) == JumpCheck::Ok, "1,024 bytes of app data check");

    auto p = payload(16);
    check(checkOlvJump(nullptr, kOlvJumpBytes) == JumpCheck::Size, "no data");
    check(checkOlvJump(p.data(), kOlvJumpBytes - 1) == JumpCheck::Size, "one byte short");
    std::vector<uint8_t> longer = p;
    longer.push_back(0);
    check(checkOlvJump(longer.data(), kOlvJumpBytes + 1) == JumpCheck::Size, "one byte long");

    p = payload(16);
    putWord(p, kOlvJumpAppDataLengthAt, 1025);
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::AppData, "an app data length of 1,025", word(checkOlvJump(p.data(), kOlvJumpBytes)));
    putWord(p, kOlvJumpAppDataLengthAt, 0xFFFFFFFFu);
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::AppData, "an app data length of 0xFFFFFFFF");

    p = payload(16);
    memset(p.data() + kOlvJumpTokenAt, 'x', kOlvJumpTokenBytes);
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Token, "a token area with no 0");
    p[kOlvJumpTokenAt + kOlvJumpTokenBytes - 1] = 0;
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Ok, "a token filling its area with its 0");

    for (uint32_t at : { kOlvJumpHostAt, kOlvJumpEndpointAt }) {
        p = payload(16);
        memset(p.data() + at, 0, kOlvJumpHostBytes);
        putText(p, at, "http://host.example.invalid/");
        check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Host, at == kOlvJumpHostAt ? "an http host" : "an http second endpoint");
        memset(p.data() + at, 0, kOlvJumpHostBytes);
        check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Host, at == kOlvJumpHostAt ? "an empty host" : "an empty second endpoint");
        putText(p, at, "https://");
        memset(p.data() + at + 8, 'a', kOlvJumpHostBytes - 8);
        check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Host, at == kOlvJumpHostAt ? "a host with no 0" : "a second endpoint with no 0");
    }

    p = payload(16);
    putWord(p, kOlvJumpFlagsAt, 0);
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Route, "no route bit");
    putWord(p, kOlvJumpFlagsAt, kOlvJumpFromCommunity | kOlvJumpFromPost);
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Route, "both route bits");
    putWord(p, kOlvJumpFlagsAt, kOlvJumpHasAppData);
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Route, "only the app data bit");
    putWord(p, kOlvJumpFlagsAt, kOlvJumpFromCommunity | 0x100);
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Ok, "an unknown bit beside the route passes");

    p = payload(kOlvNoCommunity);
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Community, "a community's jump with no community");
    p = payload(kOlvNoCommunity, "AYMHAAACAAADVHjpnXCyhQ");
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Community, "a post's jump with no community");
    check(checkOlvJump(payload(0).data(), kOlvJumpBytes) == JumpCheck::Ok, "community 0 passes");

    p = payload(16);
    putText(p, kOlvJumpPostIdAt, "AYMHAAACAAADVHjpnXCyhQ");
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::PostId, "a community's jump with a post id");
    p = payload(16);
    putWord(p, kOlvJumpFlagsAt, kOlvJumpFromPost);
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::PostId, "a post's jump with no post id");
    p = payload(16, "AYMH AAACAAADVHjpnXCyhQ");
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::PostId, "a post id with a space");
    p = payload(16, std::string(kOlvPostIdBytes, 'A'));
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::PostId, "a post id with no 0");
    p = payload(16, std::string(kOlvPostIdBytes - 1, 'A'));
    check(checkOlvJump(p.data(), kOlvJumpBytes) == JumpCheck::Ok, "a 31 character post id");

    std::vector<std::string> words;
    for (JumpCheck each : { JumpCheck::Ok, JumpCheck::Size, JumpCheck::Route, JumpCheck::Community, JumpCheck::PostId, JumpCheck::Token, JumpCheck::AppData, JumpCheck::Host, JumpCheck::Library })
        words.push_back(word(each));
    std::string all;
    for (auto& each : words)
        all += each + " ";
    check(all == "ok size route community post-id token app-data host library ", "the log words", all);
}

// MainAppParam the way the library lays it out once Initialize parsed a payload: flags at 0, the
// community at 4, the post id at 8, app data at 40 and its length at 1064.
static std::vector<uint8_t> parsed(const std::vector<uint8_t>& from)
{
    std::vector<uint8_t> param(kOlvMainAppParamBytes, 0);
    uint32_t length = olvJumpWord(from.data() + kOlvJumpAppDataLengthAt);
    uint32_t flags = olvJumpWord(from.data() + kOlvJumpFlagsAt) | (length ? kOlvJumpHasAppData : 0);
    memcpy(param.data(), &flags, 4);
    uint32_t community = olvJumpWord(from.data() + kOlvJumpCommunityAt);
    memcpy(param.data() + 4, &community, 4);
    memcpy(param.data() + 8, from.data() + kOlvJumpPostIdAt, kOlvPostIdBytes);
    memcpy(param.data() + 40, from.data() + kOlvJumpAppDataAt, length);
    memcpy(param.data() + 1064, &length, 4);
    return param;
}

static uint32_t field(const void* param, uint32_t at)
{
    uint32_t value;
    memcpy(&value, static_cast<const uint8_t*>(param) + at, 4);
    return value;
}

static uint32_t testFlags(const void* param, uint32_t mask)
{
    return (field(param, 0) & mask) != 0;
}

static uint32_t getCommunityId(const void* param)
{
    return field(param, 4);
}

static const char* getPostId(const void* param)
{
    return static_cast<const char*>(param) + 8;
}

// The library's answers: 0xC1106580 with no destination or capacity, 0xC1106800 with no data.
static uint32_t getAppData(const void* param, uint8_t* to, uint32_t* length, uint32_t capacity)
{
    if (!to || !capacity)
        return 0xC1106580u;
    uint32_t stored = field(param, 1064);
    if (!stored)
        return 0xC1106800u;
    uint32_t copied = stored < capacity ? stored : capacity;
    memcpy(to, static_cast<const uint8_t*>(param) + 40, copied);
    if (length)
        *length = copied;
    return 0x01100080u;
}

static uint32_t refuseAppData(const void*, uint8_t*, uint32_t*, uint32_t)
{
    return 0xC1106580u;
}

static OlvJumpGetters getters()
{
    OlvJumpGetters out;
    out.testFlags = testFlags;
    out.getCommunityId = getCommunityId;
    out.getPostId = getPostId;
    out.getAppData = getAppData;
    return out;
}

static void readBack()
{
    Jump jump;
    auto param = parsed(payload(16));
    JumpCheck got = readOlvJump(param.data(), getters(), jump);
    check(got == JumpCheck::Ok && jump.launchFlag == kOlvJumpFromCommunity && jump.communityId == 16 && jump.postId.empty() && jump.appData.empty(),
        "a community's jump reads back", word(got));

    std::vector<uint8_t> data = { 1, 2, 3, 0, 5 };
    param = parsed(payload(16, "AYMHAAACAAADVHjpnXCyhQ", data));
    got = readOlvJump(param.data(), getters(), jump);
    check(got == JumpCheck::Ok && jump.launchFlag == kOlvJumpFromPost && jump.communityId == 16 && jump.postId == "AYMHAAACAAADVHjpnXCyhQ" && jump.appData == data,
        "a post's jump reads back with its community and app data", word(got));

    memset(param.data(), 0xEE, param.size());
    check(jump.postId == "AYMHAAACAAADVHjpnXCyhQ" && jump.appData == data, "the jump is a copy");

    std::vector<uint8_t> full(1024);
    for (size_t i = 0; i < full.size(); ++i)
        full[i] = static_cast<uint8_t>(i * 7);
    param = parsed(payload(43, { }, full));
    got = readOlvJump(param.data(), getters(), jump);
    check(got == JumpCheck::Ok && jump.appData == full && jump.communityId == 43, "1,024 bytes of app data read back", word(got));

    Jump kept;
    auto bad = parsed(payload(16));
    uint32_t both = kOlvJumpFromCommunity | kOlvJumpFromPost;
    memcpy(bad.data(), &both, 4);
    got = readOlvJump(bad.data(), getters(), kept);
    check(got == JumpCheck::Route, "both route bits read back as route", word(got));

    bad = parsed(payload(16, "AYMHAAACAAADVHjpnXCyhQ"));
    memset(bad.data() + 8, 0, kOlvPostIdBytes);
    check(readOlvJump(bad.data(), getters(), kept) == JumpCheck::PostId, "a post's jump that lost its post id");

    OlvJumpGetters refusing = getters();
    refusing.getAppData = refuseAppData;
    param = parsed(payload(16, { }, data));
    check(readOlvJump(param.data(), refusing, kept) == JumpCheck::AppData, "a refused GetAppData");

    OlvJumpGetters missing = getters();
    missing.getPostId = nullptr;
    check(readOlvJump(param.data(), missing, kept) == JumpCheck::Library, "a missing getter");

    param = parsed(payload(16, "AYMHAAACAAADVHjpnXCyhQ", data));
    got = readOlvJump(param.data(), getters(), jump);
    std::string token(kToken);
    std::string copied(jump.appData.begin(), jump.appData.end());
    check(got == JumpCheck::Ok && jump.postId.find(token) == std::string::npos && copied.find(token) == std::string::npos, "the jump holds no token");
}

int main()
{
    anchorName();
    payloadChecks();
    readBack();
    printf("%s\n", failures ? "community-jump-test: FAILED" : "community-jump-test: all passed");
    return failures ? 1 : 0;
}
