// Mac checks for what window.wiiu.capabilities gets built from: the JSON for a page with nothing,
// with everything, and with host names that need escaping. The page side is browsertest's bridge
// check on the console.
//
//   make bridge-test

#include "BridgeCapabilities.h"
#include "WakeBridge.h"
#include "CommunityBridge.h"
#include "InputBridge.h"
#include "IdleBridge.h"
#include "SoundBridge.h"
#include "LocalStorageQuota.h"

#include <cstdio>
#include <string>

using namespace Biscotti;

static int failures;

static void check(bool ok, const char* name, const std::string& detail = { })
{
    printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, detail.empty() ? "" : ": ", detail.c_str());
    if (!ok)
        ++failures;
}

int main()
{
    check(bridgeVersionString() == std::to_string(kBridgeMajor) + "." + std::to_string(kBridgeMinor) + "." + std::to_string(kBridgePatch),
        "the version string is major.minor.patch", bridgeVersionString());

    Capabilities nothing;
    auto json = capabilitiesJSON(nothing);
    check(json == "{\"player\":false,\"keyboard\":false,\"gamepad\":false,\"storage\":false,\"mappedHosts\":[],"
                  "\"video\":false,\"playbackRate\":false,\"mediaSource\":false,\"matroska\":false,\"webAudio\":false,\"compositing\":false,\"exit\":false,\"discovery\":false,\"connect\":false,\"sound\":false,\"input\":false,\"idle\":false,\"app\":false,\"chat\":false,\"videoplayer\":false,\"cookies\":false,\"wake\":false,\"trailer\":false,\"community\":false}",
        "a page with nothing gets every name, false or empty", json);

    Capabilities player;
    player.player = true;
    json = capabilitiesJSON(player);
    check(json.find("\"player\":{\"live\":false,\"vod\":false,\"seek\":false,\"quality\":false,\"ads\":false,\"captions\":false}") != std::string::npos,
        "a player that doesn't say what it does is there with nothing on", json);

    Capabilities everything;
    everything.player = true;
    everything.playerFeatures = { true, true, true, true, true, true };
    everything.keyboard = true;
    everything.input.touch = true;
    everything.input.buttons = true;
    everything.cookies = true;
    everything.localStorage = true;
    everything.indexedDB = true;
    everything.persistentStorage = true;
    everything.mappedHosts = { "www.example.com", "media.example.net" };
    everything.video = true;
    everything.slowestRate = 0.5;
    everything.fastestRate = 2;
    everything.mediaSource = true;
    everything.matroska = true;
    everything.webAudio = true;
    everything.compositing = true;
    everything.exit = true;
    everything.discoveryPorts = { 7359, 1900 };
    everything.connect = true;
    everything.soundNames = { "touchOn", "decide" };
    everything.remotes = true;
    everything.rumble = true;
    everything.speaker = true;
    everything.rumblePatterns = { "hover", "error" };
    everything.idle = true;
    everything.app = true;
    everything.appAddress = true;
    everything.chat = true;
    everything.wake = true;
    everything.videoplayer = true;
    everything.cookieControl = true;
    everything.cookiesSealed = true;
    everything.trailer = true;
    everything.community = true;
    json = capabilitiesJSON(everything);
    check(json == "{\"player\":{\"live\":true,\"vod\":true,\"seek\":true,\"quality\":true,\"ads\":true,\"captions\":true},\"keyboard\":true,"
                  "\"gamepad\":{\"touch\":true,\"buttons\":true,\"sticks\":false,\"events\":false},"
                  "\"storage\":{\"cookies\":true,\"localStorage\":true,\"indexedDB\":true,\"persistent\":true},"
                  "\"mappedHosts\":[\"www.example.com\",\"media.example.net\"],"
                  "\"video\":true,\"playbackRate\":{\"min\":0.5,\"max\":2},\"mediaSource\":true,\"matroska\":true,\"webAudio\":true,\"compositing\":true,\"exit\":true,"
                  "\"discovery\":{\"version\":1,\"protocols\":[\"udp\",\"udp-json\"],\"ports\":[7359,1900]},"
                  "\"connect\":{\"version\":6,\"commands\":[\"play\",\"pause\",\"seek\",\"next\",\"previous\",\"shuffle\",\"repeat\",\"like\",\"forgetAccount\","
                  "\"playContext\",\"addToQueue\",\"removeFromQueue\",\"moveInQueue\",\"clearQueue\",\"playNext\",\"playQueued\","
                  "\"transfer\",\"sleepTimer\",\"pairWithCode\",\"setSetting\",\"retryNow\",\"video\",\"catalog\"]},"
                  "\"sound\":{\"version\":2,\"names\":[\"touchOn\",\"decide\"]},"
                  "\"input\":{\"version\":1,\"rumble\":true,\"speaker\":true,\"patterns\":[\"hover\",\"error\"]},"
                  "\"idle\":{\"version\":1},\"app\":{\"version\":1,\"exit\":true,\"address\":true,\"keys\":true},"
                  "\"chat\":{\"version\":6},\"videoplayer\":{\"version\":1},\"cookies\":{\"version\":1,\"sealed\":true},\"wake\":{\"version\":1},\"trailer\":{\"version\":1},\"community\":{\"version\":4}}",
        "a page with everything", json);

    Capabilities inMemory;
    inMemory.cookies = true;
    inMemory.localStorage = true;
    json = capabilitiesJSON(inMemory);
    check(json.find("\"storage\":{\"cookies\":true,\"localStorage\":true,\"indexedDB\":false,\"persistent\":false}") != std::string::npos,
        "cookies kept in memory say storage without persistent", json);

    Capabilities jellyfin;
    jellyfin.discoveryPorts = { 7359 };
    json = capabilitiesJSON(jellyfin);
    check(json.find("\"discovery\":{\"version\":" + std::to_string(Discovery::kVersion) + ",") != std::string::npos
            && json.find("\"ports\":[7359]}") != std::string::npos,
        "discovery names its version and the app's ports", json);
    check(kBridgeMajor == 1 && kBridgeMinor >= 2, "discovery came in 1.2", bridgeVersionString());
    check(kBridgeMajor == 1 && kBridgeMinor >= 10, "gamepad came in 1.10", bridgeVersionString());
    check(kBridgeMajor == 1 && kBridgeMinor >= 12, "player.reconnecting came in 1.12", bridgeVersionString());
    check(kBridgeMajor == 1 && kBridgeMinor >= 26, "community.open and the extras came in 1.25", bridgeVersionString());
    check(kBridgeMajor == 1 && kBridgeMinor >= 13, "player.caption came in 1.13", bridgeVersionString());

    Capabilities rateless;
    rateless.video = true;
    json = capabilitiesJSON(rateless);
    check(json.find("\"video\":true,\"playbackRate\":false,") != std::string::npos,
        "video whose players play every rate at 1 has playbackRate false", json);
    Capabilities rates;
    rates.video = true;
    rates.slowestRate = 0.5;
    rates.fastestRate = 2;
    json = capabilitiesJSON(rates);
    check(json.find("\"playbackRate\":{\"min\":0.5,\"max\":2},") != std::string::npos,
        "players that play a rate give playbackRate their range", json);
    rates.video = false;
    json = capabilitiesJSON(rates);
    check(json.find("\"playbackRate\":false,") != std::string::npos, "no video, no playbackRate", json);
    rates.video = true;
    rates.slowestRate = 1;
    rates.fastestRate = 1;
    json = capabilitiesJSON(rates);
    check(json.find("\"playbackRate\":false,") != std::string::npos, "a range of only 1 is no playbackRate", json);
    check(kBridgeMajor == 1 && kBridgeMinor >= 22, "playbackRate came in 1.22", bridgeVersionString());
    check(kBridgeMajor == 1 && kBridgeMinor >= 23, "matroska came in 1.23", bridgeVersionString());

    Capabilities videoMode;
    videoMode.videoplayer = true;
    json = capabilitiesJSON(videoMode);
    check(json.find("\"videoplayer\":{\"version\":" + std::to_string(VideoMode::kVersion) + "},\"cookies\":false,\"wake\":false,\"trailer\":false,\"community\":false}") != std::string::npos
            && json.find("\"connect\":false") != std::string::npos,
        "videoplayer names its version and leaves the rest as it was", json);
    check(kBridgeMajor == 1 && kBridgeMinor >= 8, "videoplayer came in 1.8", bridgeVersionString());

    Capabilities touchOnly;
    touchOnly.input.touch = true;
    json = capabilitiesJSON(touchOnly);
    check(json.find("\"gamepad\":{\"touch\":true,\"buttons\":false,\"sticks\":false,\"events\":false}") != std::string::npos, "touch alone makes gamepad an object", json);

    Capabilities odd;
    odd.mappedHosts = { "a\"b\\c", std::string("tab\there\x01") };
    json = capabilitiesJSON(odd);
    check(json.find("\"mappedHosts\":[\"a\\\"b\\\\c\",\"tab\\u0009here\\u0001\"]") != std::string::npos,
        "quotes, backslashes and control characters in a host are escaped", json);

    Capabilities sounds;
    sounds.soundNames = { "touchOn", "odd\"name" };
    json = capabilitiesJSON(sounds);
    check(json.find("\"sound\":{\"version\":" + std::to_string(kSoundVersion) + ",\"names\":[\"touchOn\",\"odd\\\"name\"]}") != std::string::npos,
        "sound names its version and the app's sounds, escaped", json);
    check(kBridgeMajor == 1 && kBridgeMinor >= 5, "sound came in 1.5", bridgeVersionString());

    Capabilities input;
    input.remotes = true;
    json = capabilitiesJSON(input);
    check(json.find("\"input\":{\"version\":" + std::to_string(kInputVersion) + ",\"rumble\":false,\"speaker\":false,\"patterns\":[]}") != std::string::npos,
        "input with no remotes yet says no rumble and no speaker", json);
    check(kBridgeMajor == 1 && kBridgeMinor >= 7 && kSoundVersion >= 2, "input and sound targets came in 1.7", bridgeVersionString());

    std::vector<RemoteInfo> remotes(2);
    remotes[0].channel = 0;
    remotes[0].kind = "remote";
    remotes[0].battery = 3;
    remotes[0].rumble = true;
    remotes[0].speaker = true;
    remotes[1].channel = 2;
    remotes[1].kind = "pro";
    remotes[1].charging = true;
    remotes[1].rumble = true;
    json = remotesJSON(remotes);
    check(json == "[{\"channel\":0,\"kind\":\"remote\",\"battery\":3,\"charging\":false,\"rumble\":true,\"speaker\":true},"
                  "{\"channel\":2,\"kind\":\"pro\",\"battery\":null,\"charging\":true,\"rumble\":true,\"speaker\":false}]",
        "remotes go over with an unknown battery as null", json);
    check(remotesJSON({ }) == "[]", "no remotes is an empty list");

    std::string inputSource = inputScript();
    check(inputSource.find("\"input\"") != std::string::npos && inputSource.find("Object.freeze(input)") != std::string::npos,
        "the input script defines a frozen input");

    std::string sound = soundScript();
    check(sound.find("\"sound\"") != std::string::npos && sound.find("play:") != std::string::npos && sound.find("mute:") != std::string::npos
            && sound.find("names:") != std::string::npos && sound.find("Object.freeze(sound)") != std::string::npos,
        "the sound script defines a frozen sound with names, play and mute");

    Capabilities idle;
    idle.idle = true;
    json = capabilitiesJSON(idle);
    check(json.find("\"idle\":{\"version\":" + std::to_string(kIdleVersion) + "}") != std::string::npos,
        "idle names its version", json);
    check(kBridgeMajor == 1 && kBridgeMinor >= 7, "idle came in 1.7", bridgeVersionString());

    std::string idleSource = idleScript();
    check(idleSource.find("\"idle\"") != std::string::npos && idleSource.find("state:") != std::string::npos
            && idleSource.find("keepAwake:") != std::string::npos && idleSource.find("setCard:") != std::string::npos
            && idleSource.find("onchange:") != std::string::npos && idleSource.find("Object.seal(idle)") != std::string::npos
            && idleSource.find("\"wiiuidle\"") != std::string::npos && idleSource.find("return function notify") != std::string::npos,
        "the idle script defines a sealed idle with state, keepAwake, setCard and onchange, and hands back notify");

    Capabilities app;
    app.app = true;
    json = capabilitiesJSON(app);
    check(json.find("\"app\":{\"version\":" + std::to_string(kAppVersion) + ",\"exit\":false,\"address\":false,\"keys\":true}") != std::string::npos,
        "app names its version, says exit and address apart, and always has keys", json);
    check(kBridgeMajor == 1 && kBridgeMinor >= 14, "app came in 1.14", bridgeVersionString());
    check(kBridgeMajor == 1 && kBridgeMinor >= 16, "chat came in 1.16", bridgeVersionString());
    check(kBridgeMajor == 1 && kBridgeMinor >= 18 && kChatVersion >= 3, "chat emotes came in 1.18 at chat version 3", bridgeVersionString());
    check(kChatVersion == 6, "chat has notice() at chat version 6", std::to_string(kChatVersion));
    check(std::string(chatScript()).find("version: { value: " + std::to_string(kChatVersion) + ",") != std::string::npos,
        "wiiu.chat.version is kChatVersion");
    check(kBridgeMajor == 1 && kBridgeMinor >= 20 && kTrailerVersion == 1, "trailer came in 1.20 at trailer version 1", bridgeVersionString());
    check(std::string(trailerScript()).find("version: { value: " + std::to_string(kTrailerVersion) + ",") != std::string::npos,
        "wiiu.trailer.version is kTrailerVersion");

    std::string appSource = appScript();
    check(appSource.find("\"app\"") != std::string::npos && appSource.find("onsuspend:") != std::string::npos
            && appSource.find("onresume:") != std::string::npos && appSource.find("address:") != std::string::npos
            && appSource.find("Object.seal(app)") != std::string::npos && appSource.find("\"wiiususpend\"") != std::string::npos
            && appSource.find("\"wiiuresume\"") != std::string::npos,
        "the app script defines a sealed app with onsuspend, onresume and address, and its two events");
    check(appKeysJSON() == "{\"MediaPlayPause\":415,\"MediaRewind\":412,\"MediaFastForward\":417,\"ColorF0Red\":403,\"ColorF1Green\":404,"
                           "\"ColorF2Yellow\":405,\"ColorF3Blue\":406,\"Info\":457,\"ChannelUp\":427,\"ChannelDown\":428}",
        "the key map has the TV codes", appKeysJSON());
    Capabilities cookies;
    cookies.cookieControl = true;
    json = capabilitiesJSON(cookies);
    check(json.find("\"cookies\":{\"version\":" + std::to_string(kCookiesVersion) + ",\"sealed\":false}") != std::string::npos,
        "cookies names its version and whether the jar is sealed", json);
    check(json.find("\"storage\":false") != std::string::npos, "cookies is apart from storage.cookies", json);
    check(kBridgeMajor == 1 && kBridgeMinor >= 15, "cookies came in 1.15", bridgeVersionString());

    std::string cookiesSource = cookiesScript();
    check(cookiesSource.find("\"cookies\"") != std::string::npos && cookiesSource.find("clearHost:") != std::string::npos
            && cookiesSource.find("signInAllowed:") != std::string::npos && cookiesSource.find("sealed:") != std::string::npos
            && cookiesSource.find("Object.freeze(cookies)") != std::string::npos && cookiesSource.find("return -1") != std::string::npos,
        "the cookies script defines a frozen cookies with clearHost, signInAllowed and sealed, and refuses a host that isn't plain");

    check(kBridgeMajor == 1 && kBridgeMinor >= 19, "wake came in 1.19", bridgeVersionString());
    check(Wake::kVersion == 1, "wake's version is 1", std::to_string(Wake::kVersion));
    std::string wakeSource = wakeScript();
    check(wakeSource.find("version: { value: " + std::to_string(Wake::kVersion) + ",") != std::string::npos, "wiiu.wake.version is Wake::kVersion");
    check(wakeSource.find("Object.freeze(wake)") != std::string::npos && wakeSource.find("\"wake\"") != std::string::npos,
        "the wake script defines a frozen wake");

    check(kBridgeMajor == 1 && kBridgeMinor >= 24, "community came in 1.24", bridgeVersionString());
    check(kBridgeMajor == 1 && kBridgeMinor >= 27, "community.pending came in 1.27", bridgeVersionString());
    check(Community::kVersion == 4, "community's version is 4", std::to_string(Community::kVersion));
    std::string communitySource = communityScript();
    check(communitySource.find("version: { value: " + std::to_string(Community::kVersion) + ",") != std::string::npos, "wiiu.community.version is Community::kVersion");
    check(communitySource.find("freeze(community)") != std::string::npos && communitySource.find("\"community\"") != std::string::npos
            && communitySource.find("return function notify(") != std::string::npos,
        "the community script defines a frozen community and hands back notify");

    check(parseLocalStorageMegabytes(nullptr) == 64 && parseLocalStorageMegabytes("") == 64, "an unset or empty quota is 64");
    check(parseLocalStorageMegabytes("5") == 5 && parseLocalStorageMegabytes("0") == 0 && parseLocalStorageMegabytes("2047") == 2047, "5, 0 and 2047 are taken as given");
    check(parseLocalStorageMegabytes("-1") == 64 && parseLocalStorageMegabytes("+5") == 64 && parseLocalStorageMegabytes(" 5") == 64, "a sign or a space is invalid");
    check(parseLocalStorageMegabytes("2048") == 64 && parseLocalStorageMegabytes("99999999999999999999999") == 64, "past 2047 is invalid");
    check(parseLocalStorageMegabytes("junk") == 64 && parseLocalStorageMegabytes("5junk") == 64 && parseLocalStorageMegabytes("1.5") == 64, "text after or instead of digits is invalid");

    std::string script = bridgeScript();
    check(script.find("\"version\"") != std::string::npos && script.find("\"capabilities\"") != std::string::npos
            && script.find("\"has\"") != std::string::npos,
        "the script defines version, capabilities and has");

    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
