/*
 * window.wiiu.connect, the part that needs no engine: what an app's Connect player tells the page,
 * what the page asks of it, and the JSON the page reads both as. Plain C++, so the Mac can test it.
 *
 * The state is a name the app picks ("playing", "paused", ...), since the page shows it and the
 * engine doesn't read it. The driver is the app's. Its commands arrive on the engine thread, and
 * takeEvents() is polled from there too, so it has to be safe to call while the driver's own
 * threads are changing the snapshot.
 *
 * Provisional.
 */

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace Biscotti {
namespace Connect {

constexpr int kVersion = 6;

struct Track {
    std::string id;
    std::string title;
    std::string artist;
    std::string album;
    std::string artUrl;
    int64_t durationMs { 0 };
    // The entry's id in the play queue, which the queue commands name. Empty outside the queue.
    std::string uid;
    // "queue" for one added to the queue, "context" for the album's or playlist's own, empty for
    // the playing one.
    std::string provider;
    // "track" or "episode".
    std::string kind { "track" };
    // An episode's show, empty for a track.
    std::string show;
    // An episode's show notes, as plain text, only on the playing one.
    std::string description;
    // The first artist's and the album's uris, empty when the metadata has none.
    std::string artistUri;
    std::string albumUri;
    // The smallest cover, which list rows draw. Empty when the entry has none.
    std::string thumbUrl;
};

// Another device on the account, as the device list shows it.
struct Device {
    std::string id;
    std::string name;
    // "computer", "smartphone", "speaker" and the like, or "unknown".
    std::string kind;
    // The one playing right now.
    bool active { false };
    // Its volume, 0 to 100, or -1 when the cluster doesn't say or the device has none.
    int volume { -1 };
};

// What another device on the account is playing while this one isn't the active one.
struct Elsewhere {
    std::string deviceId;
    std::string deviceName;
    std::string deviceKind;
    bool hasTrack { false };
    Track track;
    bool paused { false };
};

// The sleep timer: "off", "timer" (endsInMs from the snapshot's making) or "track" (the end of the
// playing one).
struct Sleep {
    std::string mode { "off" };
    int64_t endsInMs { 0 };
    // The minutes it was set for, 0 for "track" and "off".
    int minutes { 0 };
};

// The pairing fallback: the code to type at url, or link opened from the QR. Empty code when it
// isn't running.
struct PairingCode {
    std::string code;
    std::string url;
    std::string link;
    int64_t expiresInMs { 0 };
    // "waiting", "expired", "error" or "", for the line under the code.
    std::string status;
};

// The app's settings as the settings view shows them: the stream quality in kbit/s (96, 160 or
// 320), loudness normalization, lyrics and the display mode (gamePad: the GamePad runs its own page,
// "GamePad Optimized", against false for "Mirrored"). locked names the ones env.txt sets, which the page
// can't change, and soundsForced says UI_SOUNDS=1 turns the app's sounds on whatever the page says.
// kept says the app holds a settings.txt, so the page's own saved values are no longer the seed.
struct Settings {
    int quality { 160 };
    bool normalize { true };
    bool lyrics { true };
    bool gamePad { false };
    bool soundsForced { false };
    bool kept { false };
    // LYRIC_LEAD_MS from env.txt, 0 to 5000. The settings JSON carries it only when it is not 500, the default.
    int lyricLeadMs { 500 };
    std::vector<std::string> locked;
};

constexpr const char* kSettingNames[] = { "quality", "normalize", "lyrics", "gamepad" };

struct Snapshot {
    std::string state { "unpaired" };
    // What the pairing screen says, empty when there is nothing to say.
    std::string pairingText;
    bool hasTrack { false };
    Track track;
    int64_t positionMs { 0 };
    std::vector<Track> queue;
    bool shuffle { false };
    // "off", "context" or "track".
    std::string repeat { "off" };
    // Empty when there is no error.
    std::string error;
    std::vector<Device> devices;
    // The ids of the track and the queue's tracks that are in Liked Songs.
    std::vector<std::string> liked;
    // Where the playing track is in queue, -1 when it isn't there.
    int queueAt { -1 };
    bool hasElsewhere { false };
    Elsewhere elsewhere;
    Sleep sleep;
    PairingCode pairingCode;
    // What phones list the console as. The driver fills it from the one constant in the app.
    std::string deviceName;
    // Milliseconds until the next try to reach the service, 0 when no try is waiting. The page
    // counts it down from when it heard it.
    int64_t retryInMs { 0 };
    Settings settings;
    // The signed-in account's user name, empty while nobody is.
    std::string account;
    // True when persistent login is on and the signed-in account's login couldn't be stored, so the
    // next start needs the phone again.
    bool loginSaveFailed { false };
    // state without "reconnecting", so a page that loads under the chip knows what's playing.
    std::string playback { "unpaired" };
};

// type is one of state, pairing, track, position, queue, mode, error, devices, liked, elsewhere,
// sleep, pairingCode, settings, account, catalog, lyrics, lyricsState, videoState, videoStream, likeDone and commandFailed. json is the detail object the page's onevent gets, made by eventFor(), or by the
// driver for catalog, the lyrics ones, likeDone and commandFailed.
struct Event {
    std::string type;
    std::string json;
};

// The events a page installing the binding still gets from what came before it: the lyrics ones,
// which the snapshot doesn't carry. The rest are in its first snapshot.
inline std::vector<Event> eventsKeptAtInstall(std::vector<Event> events)
{
    std::vector<Event> kept;
    for (auto& event : events) {
        if (event.type == "lyrics" || event.type == "lyricsState")
            kept.push_back(std::move(event));
    }
    return kept;
}

enum class Command {
    Play, Pause, Seek, Next, Previous, Shuffle, Repeat, Like, ForgetAccount, PlayContext, AddToQueue,
    RemoveFromQueue, MoveInQueue, ClearQueue, PlayNext, PlayQueued, Transfer, SleepTimer, PairWithCode, SetSetting, RetryNow, Video
};

struct CommandRequest {
    Command command { Command::Play };
    // seek's position in ms, moveInQueue's places (up is negative) and sleepTimer's minutes (0 off,
    // -1 the end of the track).
    double number { 0 };
    // setSetting's name, one of kSettingNames, is in text and its value in number: kbit/s for
    // quality, 0 or 1 for the others.
    // shuffle's switch, like's on or off, pairWithCode's start or stop and video's show or stop.
    bool flag { false };
    // repeat's mode, like's uri, playContext's context uri, addToQueue's and playNext's uri, the
    // queue commands' uid and transfer's device id (empty for this one).
    std::string text;
    // playContext's track uri, empty to start from the top.
    std::string track;
};

// One catalog() call: a kind from kCatalogKinds and what that kind takes.
struct CatalogRequest {
    std::string kind;
    std::string uri;
    std::string query;
    int64_t offset { 0 };
};

constexpr const char* kCatalogKinds[] = {
    "liked", "albums", "artists", "shows", "playlists", "playlist", "album", "artist", "show", "search", "browse", "radio"
};

inline const char* commandName(Command command)
{
    switch (command) {
    case Command::Play: return "play";
    case Command::Pause: return "pause";
    case Command::Seek: return "seek";
    case Command::Next: return "next";
    case Command::Previous: return "previous";
    case Command::Shuffle: return "shuffle";
    case Command::Repeat: return "repeat";
    case Command::Like: return "like";
    case Command::ForgetAccount: return "forgetAccount";
    case Command::PlayContext: return "playContext";
    case Command::AddToQueue: return "addToQueue";
    case Command::RemoveFromQueue: return "removeFromQueue";
    case Command::MoveInQueue: return "moveInQueue";
    case Command::ClearQueue: return "clearQueue";
    case Command::PlayNext: return "playNext";
    case Command::PlayQueued: return "playQueued";
    case Command::Transfer: return "transfer";
    case Command::SleepTimer: return "sleepTimer";
    case Command::PairWithCode: return "pairWithCode";
    case Command::SetSetting: return "setSetting";
    case Command::RetryNow: return "retryNow";
    case Command::Video: return "video";
    }
    return "";
}

constexpr Command kCommands[] = {
    Command::Play, Command::Pause, Command::Seek, Command::Next, Command::Previous,
    Command::Shuffle, Command::Repeat, Command::Like, Command::ForgetAccount, Command::PlayContext,
    Command::AddToQueue, Command::RemoveFromQueue, Command::MoveInQueue, Command::ClearQueue, Command::PlayNext,
    Command::PlayQueued, Command::Transfer, Command::SleepTimer, Command::PairWithCode, Command::SetSetting,
    Command::RetryNow, Command::Video
};

constexpr size_t kMaxTrackId = 256;
constexpr size_t kMaxSearchQuery = 100;
constexpr int64_t kMaxCatalogOffset = 100000;
constexpr size_t kMaxUid = 64;
constexpr size_t kMaxDeviceId = 128;
// The most places one moveInQueue goes.
constexpr int kMaxQueueMove = 80;
constexpr int kMaxSleepMinutes = 180;
constexpr size_t kMaxDescription = 4096;

inline bool validUri(const std::string& uri)
{
    return uri.size() > 8 && uri.size() <= kMaxTrackId && uri.compare(0, 8, "spotify:") == 0;
}

inline bool validRepeat(const std::string& mode)
{
    return mode == "off" || mode == "context" || mode == "track";
}

// Empty when the request is one a driver can take, otherwise why not.
inline std::string refusal(const CommandRequest& request)
{
    switch (request.command) {
    case Command::Seek:
        if (!(request.number >= 0 && request.number <= 86400000.0))
            return "seek takes a position in milliseconds, 0 to 86400000";
        break;
    case Command::Like:
        if (request.text.empty() || request.text.size() > kMaxTrackId)
            return "like takes a track id";
        break;
    case Command::PlayContext:
        if (!validUri(request.text))
            return "playContext takes a context uri";
        if (!request.track.empty() && !validUri(request.track))
            return "playContext's track is a uri or empty";
        break;
    case Command::AddToQueue:
        if (!validUri(request.text))
            return "addToQueue takes a track uri";
        break;
    case Command::Repeat:
        if (!validRepeat(request.text))
            return "repeat takes off, context or track";
        break;
    case Command::RemoveFromQueue:
    case Command::PlayQueued:
        if (request.text.empty() || request.text.size() > kMaxUid)
            return std::string(commandName(request.command)) + " takes a queue uid";
        break;
    case Command::MoveInQueue:
        if (request.text.empty() || request.text.size() > kMaxUid)
            return "moveInQueue takes a queue uid";
        if (!(request.number >= -kMaxQueueMove && request.number <= kMaxQueueMove) || request.number == 0
            || request.number != static_cast<double>(static_cast<int>(request.number)))
            return "moveInQueue takes a whole number of places, -80 to 80 and not 0";
        break;
    case Command::PlayNext:
        if (!validUri(request.text))
            return "playNext takes a track or episode uri";
        break;
    case Command::Transfer:
        if (request.text.size() > kMaxDeviceId)
            return "transfer takes a device id, or nothing for this one";
        break;
    case Command::SleepTimer:
        if (!(request.number == -1 || (request.number >= 0 && request.number <= kMaxSleepMinutes))
            || request.number != static_cast<double>(static_cast<int>(request.number)))
            return "sleepTimer takes minutes, 0 to 180, or -1 for the end of the track";
        break;
    case Command::SetSetting:
        if (request.text == "quality") {
            if (request.number != 96 && request.number != 160 && request.number != 320)
                return "setSetting's quality is 96, 160 or 320";
        } else if (request.text == "normalize" || request.text == "lyrics" || request.text == "gamepad") {
            if (request.number != 0 && request.number != 1)
                return "setSetting's " + request.text + " is 0 or 1";
        } else
            return "setSetting takes quality, normalize, lyrics or gamepad";
        break;
    default:
        break;
    }
    return { };
}

inline bool catalogNeedsUri(const std::string& kind)
{
    return kind == "playlist" || kind == "album" || kind == "artist" || kind == "show" || kind == "radio";
}

// Empty when a catalog request is one a driver can take, otherwise why not. The query is trimmed
// by the caller.
inline std::string catalogRefusal(const CatalogRequest& request)
{
    bool known = false;
    for (auto* kind : kCatalogKinds)
        known = known || request.kind == kind;
    if (!known)
        return "catalog doesn't know that kind";
    if (catalogNeedsUri(request.kind) && !validUri(request.uri))
        return "catalog's " + request.kind + " takes a uri";
    if (request.kind == "search" && (request.query.empty() || request.query.size() > kMaxSearchQuery))
        return "catalog's search takes 1 to 100 characters";
    if (request.offset < 0 || request.offset > kMaxCatalogOffset)
        return "catalog's offset is 0 to 100000";
    return { };
}

// The app is a driver: it keeps the snapshot and says what changed.
class Driver {
public:
    virtual ~Driver() = default;
    // False when the driver refuses it, which a request that refusal() accepts can still get.
    virtual bool command(const CommandRequest&) = 0;
    virtual Snapshot snapshot() = 0;
    // What changed since the last call, in order.
    virtual std::vector<Event> takeEvents() = 0;
    // A request id above 0 whose answer comes as a catalog event, or 0 when the driver refuses it.
    virtual uint32_t catalog(const CatalogRequest&) { return 0; }
};

inline void appendString(std::string& out, const std::string& value)
{
    out += '"';
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 0x20) {
            char escaped[8];
            snprintf(escaped, sizeof(escaped), "\\u%04x", c);
            out += escaped;
        } else
            out += static_cast<char>(c);
    }
    out += '"';
}

inline void appendTrack(std::string& out, const Track& track)
{
    out += "{\"id\":";
    appendString(out, track.id);
    out += ",\"title\":";
    appendString(out, track.title);
    out += ",\"artist\":";
    appendString(out, track.artist);
    out += ",\"album\":";
    appendString(out, track.album);
    out += ",\"artistUri\":";
    appendString(out, track.artistUri);
    out += ",\"albumUri\":";
    appendString(out, track.albumUri);
    out += ",\"artUrl\":";
    appendString(out, track.artUrl);
    out += ",\"thumbUrl\":";
    appendString(out, track.thumbUrl);
    out += ",\"durationMs\":" + std::to_string(track.durationMs);
    out += ",\"uid\":";
    appendString(out, track.uid);
    out += ",\"provider\":";
    appendString(out, track.provider);
    out += ",\"kind\":";
    appendString(out, track.kind);
    out += ",\"show\":";
    appendString(out, track.show);
    out += ",\"description\":";
    appendString(out, track.description.size() > kMaxDescription ? track.description.substr(0, kMaxDescription) : track.description);
    out += '}';
}

inline void appendQueue(std::string& out, const std::vector<Track>& queue)
{
    out += '[';
    for (size_t i = 0; i < queue.size(); ++i) {
        if (i)
            out += ',';
        appendTrack(out, queue[i]);
    }
    out += ']';
}

inline void appendDevices(std::string& out, const std::vector<Device>& devices)
{
    out += '[';
    for (size_t i = 0; i < devices.size(); ++i) {
        if (i)
            out += ',';
        out += "{\"id\":";
        appendString(out, devices[i].id);
        out += ",\"name\":";
        appendString(out, devices[i].name);
        out += ",\"kind\":";
        appendString(out, devices[i].kind);
        out += ",\"active\":";
        out += devices[i].active ? "true" : "false";
        out += ",\"volume\":";
        out += devices[i].volume >= 0 && devices[i].volume <= 100 ? std::to_string(devices[i].volume) : std::string("null");
        out += '}';
    }
    out += ']';
}

// An object with each liked id as a key, true.
inline void appendLiked(std::string& out, const std::vector<std::string>& liked)
{
    out += '{';
    for (size_t i = 0; i < liked.size(); ++i) {
        if (i)
            out += ',';
        appendString(out, liked[i]);
        out += ":true";
    }
    out += '}';
}

inline void appendNullableString(std::string& out, const std::string& value)
{
    if (value.empty())
        out += "null";
    else
        appendString(out, value);
}

inline void appendElsewhere(std::string& out, bool has, const Elsewhere& e)
{
    if (!has) {
        out += "null";
        return;
    }
    out += "{\"deviceId\":";
    appendString(out, e.deviceId);
    out += ",\"deviceName\":";
    appendString(out, e.deviceName);
    out += ",\"deviceKind\":";
    appendString(out, e.deviceKind);
    out += ",\"track\":";
    if (e.hasTrack)
        appendTrack(out, e.track);
    else
        out += "null";
    out += ",\"paused\":";
    out += e.paused ? "true" : "false";
    out += '}';
}

inline void appendSleep(std::string& out, const Sleep& sleep)
{
    out += "{\"mode\":";
    appendString(out, sleep.mode);
    out += ",\"endsInMs\":" + std::to_string(sleep.mode == "timer" ? sleep.endsInMs : 0);
    out += ",\"minutes\":" + std::to_string(sleep.minutes) + "}";
}

inline void appendPairingCode(std::string& out, const PairingCode& code)
{
    if (code.code.empty() && code.status.empty()) {
        out += "null";
        return;
    }
    out += "{\"code\":";
    appendString(out, code.code);
    out += ",\"url\":";
    appendString(out, code.url);
    out += ",\"link\":";
    appendString(out, code.link);
    out += ",\"expiresInMs\":" + std::to_string(code.expiresInMs);
    out += ",\"status\":";
    appendString(out, code.status);
    out += '}';
}

inline void appendSettings(std::string& out, const Settings& s)
{
    out += "{\"quality\":" + std::to_string(s.quality);
    out += std::string(",\"normalize\":") + (s.normalize ? "true" : "false");
    out += std::string(",\"lyrics\":") + (s.lyrics ? "true" : "false");
    out += std::string(",\"gamepad\":") + (s.gamePad ? "true" : "false");
    out += std::string(",\"soundsForced\":") + (s.soundsForced ? "true" : "false");
    out += std::string(",\"kept\":") + (s.kept ? "true" : "false");
    if (s.lyricLeadMs != 500)
        out += ",\"lyricLeadMs\":" + std::to_string(s.lyricLeadMs);
    out += ",\"locked\":[";
    for (size_t i = 0; i < s.locked.size(); ++i) {
        if (i)
            out += ',';
        appendString(out, s.locked[i]);
    }
    out += "]}";
}

// What window.wiiu.connect.snapshot says.
inline std::string snapshotJSON(const Snapshot& s)
{
    std::string out = "{\"state\":";
    appendString(out, s.state);
    out += ",\"pairingText\":";
    appendNullableString(out, s.pairingText);
    out += ",\"track\":";
    if (s.hasTrack)
        appendTrack(out, s.track);
    else
        out += "null";
    out += ",\"positionMs\":" + std::to_string(s.positionMs);
    out += ",\"queue\":";
    appendQueue(out, s.queue);
    out += ",\"shuffle\":";
    out += s.shuffle ? "true" : "false";
    out += ",\"repeat\":";
    appendString(out, s.repeat);
    out += ",\"error\":";
    appendNullableString(out, s.error);
    out += ",\"devices\":";
    appendDevices(out, s.devices);
    out += ",\"liked\":";
    appendLiked(out, s.liked);
    out += ",\"queueAt\":" + std::to_string(s.queueAt);
    out += ",\"elsewhere\":";
    appendElsewhere(out, s.hasElsewhere, s.elsewhere);
    out += ",\"sleep\":";
    appendSleep(out, s.sleep);
    out += ",\"pairingCode\":";
    appendPairingCode(out, s.pairingCode);
    out += ",\"deviceName\":";
    appendString(out, s.deviceName);
    out += ",\"retryInMs\":" + std::to_string(s.retryInMs);
    out += ",\"settings\":";
    appendSettings(out, s.settings);
    out += ",\"account\":";
    appendString(out, s.account);
    out += std::string(",\"loginSaveFailed\":") + (s.loginSaveFailed ? "true" : "false");
    out += ",\"playback\":";
    appendString(out, s.playback);
    out += '}';
    return out;
}

// The event of this type for what the snapshot says now.
inline Event eventFor(const std::string& type, const Snapshot& s)
{
    std::string json;
    if (type == "state") {
        json = "{\"state\":";
        appendString(json, s.state);
        json += '}';
    } else if (type == "pairing") {
        json = "{\"text\":";
        appendNullableString(json, s.pairingText);
        json += '}';
    } else if (type == "track") {
        json = "{\"track\":";
        if (s.hasTrack)
            appendTrack(json, s.track);
        else
            json += "null";
        json += '}';
    } else if (type == "position") {
        json = "{\"positionMs\":" + std::to_string(s.positionMs) + ",\"durationMs\":" + std::to_string(s.hasTrack ? s.track.durationMs : 0) + "}";
    } else if (type == "queue") {
        json = "{\"queue\":";
        appendQueue(json, s.queue);
        json += ",\"at\":" + std::to_string(s.queueAt) + "}";
    } else if (type == "mode") {
        json = std::string("{\"shuffle\":") + (s.shuffle ? "true" : "false") + ",\"repeat\":";
        appendString(json, s.repeat);
        json += '}';
    } else if (type == "error") {
        json = "{\"error\":";
        appendNullableString(json, s.error);
        json += ",\"retryInMs\":" + std::to_string(s.retryInMs) + '}';
    } else if (type == "devices") {
        json = "{\"devices\":";
        appendDevices(json, s.devices);
        json += '}';
    } else if (type == "liked") {
        json = "{\"liked\":";
        appendLiked(json, s.liked);
        json += '}';
    } else if (type == "elsewhere") {
        json = "{\"elsewhere\":";
        appendElsewhere(json, s.hasElsewhere, s.elsewhere);
        json += '}';
    } else if (type == "sleep") {
        json = "{\"sleep\":";
        appendSleep(json, s.sleep);
        json += '}';
    } else if (type == "pairingCode") {
        json = "{\"pairingCode\":";
        appendPairingCode(json, s.pairingCode);
        json += '}';
    } else if (type == "settings") {
        json = "{\"settings\":";
        appendSettings(json, s.settings);
        json += '}';
    } else if (type == "account") {
        json = "{\"account\":";
        appendString(json, s.account);
        json += std::string(",\"loginSaveFailed\":") + (s.loginSaveFailed ? "true" : "false");
        json += '}';
    }
    return { type, json };
}

// The connect capability: its version and the commands the page can call.
inline std::string capabilityJSON()
{
    std::string out = "{\"version\":" + std::to_string(kVersion) + ",\"commands\":[";
    for (auto command : kCommands) {
        appendString(out, commandName(command));
        out += ',';
    }
    out += "\"catalog\"]}";
    return out;
}

} // namespace Connect
} // namespace Biscotti
