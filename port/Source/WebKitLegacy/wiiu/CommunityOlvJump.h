/*
 * The jump a Miiverse community or post starts the app with: the standard argument it arrives under,
 * the payload's layout, the checks the payload passes before the library parses it, and how the jump
 * is copied out of nn::olv::MainAppParam once Initialize read it. Plain C++ over function pointers,
 * so the Mac tests it with a made-up payload and stand-ins for the library's getters.
 *
 * The payload carries a service token and two host names. Nothing here copies, returns or logs them;
 * the checks only bound them.
 */

#pragma once

#include "Community.h"
#include "CommunityOlvPost.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace Biscotti {
namespace Community {

constexpr char kOlvJumpAnchor[] = "olv_miiverse_to_main_anchor";

// The payload, 2,096 bytes. Its numbers are big-endian. The library's parser reads every offset
// without checking the size, so a shorter payload never reaches it.
constexpr uint32_t kOlvJumpBytes = 2096;
constexpr uint32_t kOlvJumpFlagsAt = 0;
constexpr uint32_t kOlvJumpCommunityAt = 4;
constexpr uint32_t kOlvJumpTokenAt = 8;
constexpr uint32_t kOlvJumpTokenBytes = 513;
constexpr uint32_t kOlvJumpAppDataAt = 521;
constexpr uint32_t kOlvJumpAppDataMax = 1024;
constexpr uint32_t kOlvJumpAppDataLengthAt = 1548;
constexpr uint32_t kOlvJumpPostIdAt = 1552;
constexpr uint32_t kOlvJumpHostAt = 1584;
constexpr uint32_t kOlvJumpEndpointAt = 1840;
constexpr uint32_t kOlvJumpHostBytes = 256;
static_assert(kOlvJumpAppDataAt + kOlvJumpAppDataMax <= kOlvJumpAppDataLengthAt, "app data ends before its length");
static_assert(kOlvJumpPostIdAt + kOlvPostIdBytes == kOlvJumpHostAt, "the post id ends at the host");
static_assert(kOlvJumpEndpointAt + kOlvJumpHostBytes == kOlvJumpBytes, "the second endpoint ends the payload");

// The route bits. A jump has exactly one of the first two. The library adds kOlvJumpHasAppData when
// the app data's length isn't 0. Other bits are passed through and mean nothing here.
constexpr uint32_t kOlvJumpFromCommunity = 0x1;
constexpr uint32_t kOlvJumpFromPost = 0x2;
constexpr uint32_t kOlvJumpHasAppData = 0x4;
constexpr uint32_t kOlvNoCommunity = 0xFFFFFFFFu;

// nn::olv::MainAppParam. Its constructor leaves the flags word alone, so the storage is zeroed first.
constexpr uint32_t kOlvMainAppParamBytes = 4096;

// The jump failed a check, by its fixed log word. None of them name a value.
enum class JumpCheck {
    Ok,
    Size,
    Route,
    Community,
    PostId,
    Token,
    AppData,
    Host,
    Library,
};

inline const char* jumpCheckWord(JumpCheck check)
{
    switch (check) {
    case JumpCheck::Ok:
        return "ok";
    case JumpCheck::Size:
        return "size";
    case JumpCheck::Route:
        return "route";
    case JumpCheck::Community:
        return "community";
    case JumpCheck::PostId:
        return "post-id";
    case JumpCheck::Token:
        return "token";
    case JumpCheck::AppData:
        return "app-data";
    case JumpCheck::Host:
        return "host";
    case JumpCheck::Library:
        return "library";
    }
    return "";
}

inline uint32_t olvJumpWord(const uint8_t* at)
{
    return static_cast<uint32_t>(at[0]) << 24 | static_cast<uint32_t>(at[1]) << 16 | static_cast<uint32_t>(at[2]) << 8 | at[3];
}

// A string area holds its 0.
inline bool olvJumpBounded(const uint8_t* at, uint32_t bytes)
{
    return memchr(at, 0, bytes) != nullptr;
}

// The route that `flags` names: kOlvJumpFromCommunity, kOlvJumpFromPost, or 0 for neither or both.
inline uint32_t olvJumpRoute(bool fromCommunity, bool fromPost)
{
    if (fromCommunity == fromPost)
        return 0;
    return fromCommunity ? kOlvJumpFromCommunity : kOlvJumpFromPost;
}

// The route and its ids hang together: a community's jump has no post id, a post's has one, and both
// name a community.
inline JumpCheck olvJumpRouteCheck(uint32_t route, uint32_t communityId, const std::string& postId)
{
    if (!route)
        return JumpCheck::Route;
    if (communityId == kOlvNoCommunity)
        return JumpCheck::Community;
    if ((route == kOlvJumpFromPost) == postId.empty())
        return JumpCheck::PostId;
    return JumpCheck::Ok;
}

// Checks the standard argument's data before the library parses it: the exact size, every string
// area ending inside itself, both endpoints starting with https://, the route and the app data's
// length.
inline JumpCheck checkOlvJump(const void* data, uint32_t bytes)
{
    if (!data || bytes != kOlvJumpBytes)
        return JumpCheck::Size;
    auto* payload = static_cast<const uint8_t*>(data);
    if (!olvJumpBounded(payload + kOlvJumpTokenAt, kOlvJumpTokenBytes))
        return JumpCheck::Token;
    for (uint32_t at : { kOlvJumpHostAt, kOlvJumpEndpointAt }) {
        if (!olvJumpBounded(payload + at, kOlvJumpHostBytes) || strncmp(reinterpret_cast<const char*>(payload + at), "https://", 8))
            return JumpCheck::Host;
    }
    if (olvJumpWord(payload + kOlvJumpAppDataLengthAt) > kOlvJumpAppDataMax)
        return JumpCheck::AppData;
    auto* postId = reinterpret_cast<const char*>(payload + kOlvJumpPostIdAt);
    if (!olvJumpBounded(payload + kOlvJumpPostIdAt, kOlvPostIdBytes) || (postId[0] && olvPostId(postId).empty()))
        return JumpCheck::PostId;
    uint32_t flags = olvJumpWord(payload + kOlvJumpFlagsAt);
    uint32_t route = olvJumpRoute(flags & kOlvJumpFromCommunity, flags & kOlvJumpFromPost);
    return olvJumpRouteCheck(route, olvJumpWord(payload + kOlvJumpCommunityAt), olvPostId(postId));
}

// MainAppParam's getters. A null one isn't exported. TestFlags answers whether any bit of the mask
// is set.
struct OlvJumpGetters {
    uint32_t (*testFlags)(const void*, uint32_t) { nullptr };
    uint32_t (*getCommunityId)(const void*) { nullptr };
    const char* (*getPostId)(const void*) { nullptr };
    uint32_t (*getAppData)(const void*, uint8_t*, uint32_t*, uint32_t) { nullptr };
};

inline bool olvJumpGettersFound(const OlvJumpGetters& getters)
{
    return getters.testFlags && getters.getCommunityId && getters.getPostId && getters.getAppData;
}

// Copies the jump out of a MainAppParam that Initialize filled in. `read` holds the jump only when
// the answer is Ok.
inline JumpCheck readOlvJump(const void* param, const OlvJumpGetters& getters, Jump& read)
{
    if (!olvJumpGettersFound(getters))
        return JumpCheck::Library;
    read.appData.clear();
    bool fromCommunity = getters.testFlags(param, kOlvJumpFromCommunity);
    bool fromPost = getters.testFlags(param, kOlvJumpFromPost);
    read.launchFlag = olvJumpRoute(fromCommunity, fromPost);
    read.communityId = getters.getCommunityId(param);
    read.postId = olvPostId(getters.getPostId(param));
    JumpCheck check = olvJumpRouteCheck(read.launchFlag, read.communityId, read.postId);
    if (check != JumpCheck::Ok)
        return check;
    if (getters.testFlags(param, kOlvJumpHasAppData)) {
        read.appData.assign(kOlvJumpAppDataMax, 0);
        uint32_t length = 0;
        if (!olvSucceeded(getters.getAppData(param, read.appData.data(), &length, kOlvJumpAppDataMax)) || !length || length > kOlvJumpAppDataMax)
            return JumpCheck::AppData;
        read.appData.erase(read.appData.begin() + length, read.appData.end());
    }
    return JumpCheck::Ok;
}

} // namespace Community
} // namespace Biscotti
