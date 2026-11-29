// The Miiverse homebrew community on each revival, as the Config an app hands View::setCommunity,
// so a page's window.wiiu.community.open() with no arguments opens it on the revival the console
// is on. The engine picks the revival from the host in nn_olv: Nintendo's, none, or more than one
// is refused as "revival", never sent to one of these.
//
// Only a native community id reaches the library. webPath is where the community is on the
// revival's website, for people to read; a web id isn't the console's id, and none is converted.
// A row with id 0 has no native id yet, and the open is refused as "community".
//
// WEBKIT_COMMUNITY_ID_PROTAVERSE, _JUXT and _ROSEVERSE in env.txt replace a row's id, for opening
// and for posting, without a new build. A value is decimal, 1 to 0xFFFFFFFE; anything else is
// ignored and the table's id stays.
//
// An app has its own row in kHomebrewAppCommunities only when the revival has a community unique to
// it. Every other app, and any revival the app has no row for, uses the generic row above.
//
// Provisional.

#pragma once

#include "Community.h"
#include "CommunityPlatform.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace Present {

struct HomebrewCommunity {
    Biscotti::Community::Revival revival;
    // The console's community id, 0 for not known.
    uint32_t communityId;
    // Under the revival's Miiverse site, "" for none written down. Never parsed.
    const char* webPath;
    // A console run opened the portal on it, and posted to it.
    bool openVerified;
    bool postVerified;
};

// Protaverse's 16 is its general community.
constexpr HomebrewCommunity kHomebrewCommunities[] = {
    { Biscotti::Community::Revival::Protaverse, 16, "communities/16", true, false },
    { Biscotti::Community::Revival::Juxt, 800, "titles/1572001959412633600/", false, true },
    { Biscotti::Community::Revival::Roseverse, 139, "titles/6021275601512021567/6021275601512021569", false, true },
};
constexpr size_t kHomebrewCommunityCount = sizeof(kHomebrewCommunities) / sizeof(kHomebrewCommunities[0]);

// An app's own community on a revival. `app` is the short key the app passes to
// homebrewCommunityConfig. A row with id 0 is skipped and the generic row is used.
struct HomebrewAppCommunity {
    const char* app;
    Biscotti::Community::Revival revival;
    uint32_t communityId;
    // What the page's community.name says for the row.
    const char* name;
    // A console run opened the portal on it, and posted to it.
    bool openVerified;
    bool postVerified;
};

constexpr HomebrewAppCommunity kHomebrewAppCommunities[] = {
    { "twitchtv", Biscotti::Community::Revival::Protaverse, 146, "TwitchU", false, false },
};
constexpr size_t kHomebrewAppCommunityCount = sizeof(kHomebrewAppCommunities) / sizeof(kHomebrewAppCommunities[0]);

// What the page's community.name says for a generic row.
constexpr const char* kHomebrewCommunityName = "Homebrew";

// The row for a revival, nullptr for None.
inline const HomebrewCommunity* homebrewCommunity(Biscotti::Community::Revival revival)
{
    for (auto& row : kHomebrewCommunities) {
        if (row.revival == revival)
            return &row;
    }
    return nullptr;
}

// The row in `rows` for an app and a revival, nullptr when there is none with an id.
inline const HomebrewAppCommunity* homebrewAppCommunityIn(const HomebrewAppCommunity* rows, size_t count, const char* app, Biscotti::Community::Revival revival)
{
    if (!app || !*app)
        return nullptr;
    for (size_t i = 0; i < count; ++i) {
        if (rows[i].revival == revival && rows[i].communityId && std::string(rows[i].app) == app)
            return &rows[i];
    }
    return nullptr;
}

// The app's own row for a revival, nullptr when it has none with an id.
inline const HomebrewAppCommunity* homebrewAppCommunity(const char* app, Biscotti::Community::Revival revival)
{
    return homebrewAppCommunityIn(kHomebrewAppCommunities, kHomebrewAppCommunityCount, app, revival);
}

// The largest community id a post packet carries.
constexpr uint32_t kHomebrewCommunityIdMax = 0xFFFFFFFEu;

// The env.txt switch that replaces a revival's id.
inline const char* homebrewCommunityIdSwitch(Biscotti::Community::Revival revival)
{
    switch (revival) {
    case Biscotti::Community::Revival::Protaverse:
        return "WEBKIT_COMMUNITY_ID_PROTAVERSE";
    case Biscotti::Community::Revival::Juxt:
        return "WEBKIT_COMMUNITY_ID_JUXT";
    case Biscotti::Community::Revival::Roseverse:
        return "WEBKIT_COMMUNITY_ID_ROSEVERSE";
    case Biscotti::Community::Revival::None:
        break;
    }
    return "";
}

inline const char* homebrewRevivalName(Biscotti::Community::Revival revival)
{
    switch (revival) {
    case Biscotti::Community::Revival::Protaverse:
        return "protaverse";
    case Biscotti::Community::Revival::Juxt:
        return "juxt";
    case Biscotti::Community::Revival::Roseverse:
        return "roseverse";
    case Biscotti::Community::Revival::None:
        break;
    }
    return "none";
}

// A decimal id from 1 to kHomebrewCommunityIdMax, false for anything else.
inline bool parseHomebrewCommunityId(const char* text, uint32_t& id)
{
    if (!text || *text < '0' || *text > '9')
        return false;
    char* end = nullptr;
    unsigned long long parsed = strtoull(text, &end, 10);
    if (*end || !parsed || parsed > kHomebrewCommunityIdMax)
        return false;
    id = static_cast<uint32_t>(parsed);
    return true;
}

inline const char* homebrewEnv(const char* name)
{
    return getenv(name);
}

// The app's own title id and access key, with each revival's homebrew community as its target. The
// id is the app's own row for that revival if `appKey` has one, else the generic row, unless the
// revival's switch in env.txt (read through `get`) holds a valid one. An empty `appKey` is the
// generic rows only.
// The name is the app row's own when the app has one for the revival, even if env.txt replaced its id,
// else Homebrew.
// A revival with no id gets id 0 and no name. Without a title id or access key the Config isn't
// usable and the View leaves window.wiiu.community out. `note`, when given, gets one line for the
// log: each revival's id and where it came from, `app table`, `table` or `env.txt`, and the name of a switch
// that was set but not valid. It carries no key and no value.
inline Biscotti::Community::Config homebrewCommunityConfig(uint64_t titleId, uint32_t accessKey, std::string* note = nullptr,
    const char* (*get)(const char*) = homebrewEnv, const char* appKey = "")
{
    Biscotti::Community::Config config;
    config.titleId = titleId;
    config.accessKey = accessKey;
    std::string line;
    std::string invalid;
    for (auto& row : kHomebrewCommunities) {
        Biscotti::Community::Target target;
        target.communityId = row.communityId;
        const char* source = "table";
        const char* targetName = kHomebrewCommunityName;
        if (auto* own = homebrewAppCommunity(appKey, row.revival)) {
            target.communityId = own->communityId;
            targetName = own->name;
            source = "app table";
        }
        const char* name = homebrewCommunityIdSwitch(row.revival);
        const char* value = get(name);
        uint32_t id = 0;
        if (parseHomebrewCommunityId(value, id)) {
            target.communityId = id;
            source = "env.txt";
        } else if (value && *value) {
            invalid += std::string(invalid.empty() ? "" : ", ") + name;
        }
        if (target.communityId)
            target.name = targetName;
        if (!line.empty())
            line += ", ";
        line += std::string(homebrewRevivalName(row.revival)) + " " + (target.communityId ? std::to_string(target.communityId) : "none") + " " + source;
        switch (row.revival) {
        case Biscotti::Community::Revival::Protaverse:
            config.protaverse = target;
            break;
        case Biscotti::Community::Revival::Juxt:
            config.juxt = target;
            break;
        case Biscotti::Community::Revival::Roseverse:
            config.roseverse = target;
            break;
        case Biscotti::Community::Revival::None:
            break;
        }
    }
    if (!invalid.empty())
        line += "; " + invalid + " not a valid id, kept the table's";
    if (note)
        *note = line;
    return config;
}

struct OwnTitle {
    uint64_t titleId { 0 };
    // olv_accesskey from the title's own meta.xml, 0 when it has none or didn't read.
    uint32_t accessKey { 0 };
    // Against what the build declared with biscotti_community_title, if it did.
    Biscotti::Community::TitleMatch match { Biscotti::Community::TitleMatch::NotDeclared };
    // For the log. Never carries the key.
    std::string note;
};

// The note for a title context read back through `calls`, and the match against `declared`.
inline OwnTitle ownTitle(const Biscotti::Community::TitleCalls& calls, const Biscotti::Community::DeclaredTitle& declared)
{
    using namespace Biscotti::Community;
    TitleContext context = readTitleContext(calls);
    OwnTitle own;
    own.titleId = context.titleId;
    own.accessKey = context.accessKey;
    own.match = titleMatch(declared, context);
    const char* match = titleMatchLine(own.match);
    char note[128];
    if (!context.titleId)
        snprintf(note, sizeof(note), "no title id, %s", match);
    else if (!context.metaRead)
        snprintf(note, sizeof(note), "the meta didn't read, 0x%08X, %s", static_cast<unsigned>(context.metaResult), match);
    else
        snprintf(note, sizeof(note), "the meta %s an access key, %s", context.accessKey ? "has" : "has no", match);
    own.note = note;
    return own;
}

#ifdef __WIIU__
// The running title's id and its meta.xml's access key, which the engine checks against the
// Config's before it starts the library.
inline OwnTitle ownTitle()
{
    return ownTitle(Biscotti::Community::titleCalls(), Biscotti::Community::declaredTitle());
}
#endif

} // namespace Present
