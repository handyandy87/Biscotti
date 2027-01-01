/*
 * The engine as the Wii U app sees it. A View is one page, painted into pixels the app copies to the
 * screen, or composited on the GPU into a texture the app's screen draws, and driven by the app's
 * frame loop: iterate() and paint() or composite() once a frame, input as it comes. Only standard
 * types cross this line, and GX2's texture struct by name, so the app builds without WebKit's
 * headers or config.
 *
 * Each declaration's comment starts with how settled it is: Public, Provisional or Internal, which
 * webkit/docs/sdk/stability.md explains and lists. A member with none goes with its class.
 */

#pragma once

#include "ConnectModel.h"
#include "BiscottiPlayer.h"
#include "BiscottiVersion.h"
#include "StoragePaths.h"
#include "VideoMode.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct GX2Texture;

namespace Media {
class ElementPlayer;
}

namespace Biscotti {
namespace Community {
struct Config;
}

// Public.
// Once, before any View, on the thread that goes on to make and drive the Views. That thread has to
// be made to run on core 1 only, where WebKit keeps its script and collector threads, since the
// garbage collector stops the threads it scans by keeping core 1 to itself. dataDirectory takes
// caches, cookies and web storage, in accounts/<persistent id> for the account signed in unless
// WEBKIT_ACCOUNT_PROFILES=0; resourceDirectory holds what the engine only reads: ICU's data
// archive and the images WebCore asks for by name. log, if there is one, hears when each step of
// this and of shutdown() begins and what it came to, so anything it captures has to outlive
// shutdown().
void initialize(const std::string& dataDirectory, const std::string& resourceDirectory,
    const std::function<void(const std::string&)>& log = { });

// Provisional.
// Whether the app's network link is up, asked after initialize(). With it down, it asks the console
// to connect without waiting, at most once every 10 s, and the log gets "network: link down,
// connecting". The first check that finds it up again logs "network: link up, <address>". Engine
// load failures and media requests check it on their own. With WEBKIT_LINK_CHECK=0 it's always up.
bool linkUp();

// Provisional.
// Compositing (View::setCompositing) draws on the app's GPU. GX2 takes commands from one core, the
// one that set it up, and the app's screen puts frames up from a thread there, so the engine holds
// the app's GPU lock around what it sends: lock takes it and says whether something else sent
// commands since the engine last held it, and available, asked while holding it, is false while the
// HOME menu has the GPU. context goes back to each call.
struct GPU {
    bool (*lock)(void* context) { nullptr };
    void (*unlock)(void* context) { nullptr };
    bool (*available)(void* context) { nullptr };
    void* context { nullptr };
};

// Provisional.
// Once, after initialize() and before any View composites, on the thread that drives the Views,
// which has to be on GX2's core. False when the engine can't draw there, with the reason in the
// system log. stopCompositing() comes after the last compositing View is gone.
bool startCompositing(const GPU&);
// Provisional.
void stopCompositing();

// Public.
// Sends every connection for host to address, an IPv4 address or another name, whatever DNS
// says, on any port. host still goes in SNI and the Host header, and the certificate still has to
// be for host. With sendCookies false, requests to host leave without its cookies, while its pages'
// scripts still read them. After initialize, before the first View.
void mapHost(const std::string& host, const std::string& address, bool sendCookies = true);

// Public.
// Adds the PEM root certificates in the file at path to the ones HTTPS checks servers against,
// after the engine's own, for an app that trusts a root of its own. Both go into trust-roots.crt in
// the data folder, written only when it doesn't already hold them, and curl checks against that
// file from then on. After initialize, before the first View. Returns what it did, for a log.
std::string addTrustRoots(const std::string& path);

// Public.
// The file HTTPS checks servers against, the engine's roots and any the app added, for the app's
// own curl transfers to check against the same.
std::string trustRootsFile();

// Public.
// The user agent a View's pages and requests get when the app sets none, for the app's own
// requests to send the same.
std::string defaultUserAgent();

// Provisional.
// Reads an Adblock Plus filter list, EasyList's format, that every View checks what its page asks
// for against, and keeps what it made of it in the data folder for the next start with the same
// list. A .dat path is a list the engine's parser already serialized, which loads without parsing.
// An empty path turns the filter off. Returns what it did, for a log. After initialize.
std::string setAdFilterList(const std::string& path);

// Provisional.
// The same on a thread of its own, below every other thread on its core, since a list the size of
// EasyList takes seconds to parse, tens of them on the console. The filter in use stays until the new
// one is ready, then done gets what was done, on the engine thread. A later call of either wins over
// one still working. done isn't called once shutdown starts.
void setAdFilterListInBackground(const std::string& path, std::function<void(const std::string&)> done);

// Public.
// The disk cache's size in bytes, set before the first View. It's 32 MiB, which is also as big as
// it goes, unless an app asks for less, and 0 turns it off.
void setDiskCacheSize(uint64_t bytes);

// Provisional.
// Whether cookies are kept in the data folder across starts, opening the cookie jar if nothing has
// yet. False once the jar fell back to memory, which it does when its file can't be opened, and
// while a file that couldn't be read at start still can't be.
bool cookiesKeptOnDisk();

// Provisional.
// Hands the SD card writer the cookie jar's changes still waiting on its 3 s save timer, and web
// storage's waiting changes to its storage thread, which hands them on. On the engine thread.
// Returns a line for the log. iterate() runs it when a HOME release asks (StorageSave.h).
std::string saveStorage();

// Public.
// Runs what the engine has due: timers, network results, script. Once a frame. A release the memory
// watchdog asked for runs here too.
void iterate();

// Provisional.
// Runs on the engine thread, from iterate(), when the memory guard stopped a page's script before
// malloc ran out, or when a hard memory release leaves the app over WEBKIT_MEMORY_HARD_MIB (only with
// WEBKIT_MEMORY_PRESSURE=1). The engine has run its hard release by then, so the app can tell the
// viewer and reload, leave the page or quit. View::stoppedScript says which page's script it was.
// Without a handler the engine only logs.
void setMemoryExhaustedHandler(void (*handler)());

// Provisional.
// Drops every page the back/forward cache holds, then runs the memory watchdog's soft release, on the
// engine thread. A Back to a dropped page loads it again. Logs the cache's page count and the memory
// cache's live and dead KiB before and after.
void releaseCachedPages();

// Public.
// Stops the network thread, writes out storage and stops the console's audio, telling initialize's
// log when each step starts and how long it took. Before the app exits.
void shutdown();

// Provisional.
// The app is exiting: every window.wiiu.community post or open stops before its next Miiverse
// library call, and this waits up to waitMs for their threads to end. True when none is left; one
// still inside a library call is left to the process's end. On the main thread before the engine
// thread is stopped, never inside a ProcUI callback.
bool stopCommunity(unsigned waitMs);

// Provisional.
// Draws a page's check boxes, radio buttons, push buttons, search fields' clear buttons and the
// arrow of a <select> whose box CSS draws from a skin file in the format of the console Internet
// Browser's Skin.dat. An empty path goes back to the engine's own. Returns what it did, for a log.
std::string setFormControlSkin(const std::string& path);
// Provisional.
// The same from a skin file's bytes, which the engine copies. Empty goes back to the engine's own.
std::string setFormControlSkin(const std::vector<uint8_t>& bytes);

// Provisional.
// Pages loaded from files under folder, an absolute path, read any origin the way the app's own
// pages under /vol/content do. Only for a folder whose pages the app wrote itself: every other local
// page keeps the file: origin's limits. Call it on the engine thread. False for a relative path.
bool trustLocalFolder(const std::string& folder);

// Public.
// A style sheet under every page's own, by URL; a data: URL carries the sheet in it. Empty takes it
// away.
void setUserStyleSheet(const std::string& url);

// Provisional.
// Makes the player behind each <video> and <audio> element, video true for a <video>. Without one,
// every media type reads as unsupported and nothing plays. Set it before the first View, and clear
// it before whatever it makes from goes away: every player it made goes with it, on this thread.
// slowestRate and fastestRate are the playbackRates its players play, which a page reads as
// capabilities.playbackRate; both 0 for players that play every rate at 1.
void setElementPlayers(std::function<std::unique_ptr<Media::ElementPlayer>(bool video)>, double slowestRate = 0, double fastestRate = 0);
// Provisional.
// Whether every start of a <video> or <audio> needs a touch or a button press the page is handling,
// muted or not, the console browser's rule. Off by default, which leaves WebKit's own.
void setMediaNeedsGesture(bool);
// Provisional.
// Lets an A press or a tap the app hands a View stand for a gesture: a start within seconds of one
// plays, the A press being Key::Enter. Above 0 it takes the place of WebKit's own gesture rule on
// every View made after it. 0, the default, leaves things as they are.
void setMediaInputWindow(double seconds);

// Public.
enum class Key {
    Up,
    Down,
    Left,
    Right,
    Enter,
    Escape,
    Backspace,
    Tab,
    PageUp,
    PageDown,
    Home,
    End,
    Space,
    // Remote and keyboard keys a TV page reacts to. The media ones carry the codes TV browsers
    // send, 415, 412 and 417, not Windows' own.
    MediaPlayPause,
    MediaRewind,
    MediaFastForward,
    BrowserSearch,
    BrowserHome,
    // The color, info and channel keys of a TV remote, with the codes webOS and Tizen send: 403 to
    // 406, 457, 427 and 428.
    ColorF0Red,
    ColorF1Green,
    ColorF2Yellow,
    ColorF3Blue,
    Info,
    ChannelUp,
    ChannelDown,
};

// Public.
enum class Pointer {
    Down,
    Move,
    Up,
    // The pointer left the view, which a touch does when the finger lifts: the page gets a mouse
    // move to a point outside it, so what was hovered gets its mouseleave and :hover lets go.
    Leave,
};

// Public.
// Where a touch gesture is in its course, for View::scroll.
enum class ScrollPhase {
    None,
    Began,
    Changed,
    Ended,
    // The glide after the finger lifted, and its end.
    Momentum,
    MomentumEnded,
};

// Public.
// Where a scroll comes from: the finger's point in view pixels, the gesture's phase, and how long
// ago in ms its sample was taken.
struct ScrollAt {
    int x { 0 };
    int y { 0 };
    ScrollPhase phase { ScrollPhase::None };
    double ageMs { 0 };
};

// Public.
// A text field that took focus, what an app needs to bring up a keyboard for it.
struct TextField {
    std::string value;
    std::string placeholder;
    // In characters, -1 for none.
    int maxLength { -1 };
    bool password { false };
    bool multiline { false };
    // Whether OK on the keyboard should also send Enter once the text is in: every input, and a
    // textarea that's a search or chat box. KEYBOARD_ENTER_ON_OK=0 makes it false for all. A
    // one-row textarea's value has its line breaks taken out, so it opens the keyboard clean.
    bool enterOnOk { false };
};

// Public.
struct ViewClient {
    std::function<void(const std::string& title)> titleChanged;
    std::function<void(const std::string& url)> urlChanged;
    // The main frame starts a navigation: a load of any kind, a link, a form, a reload or a move
    // through history, but not a move within the page. loadFinished comes once for each, when it's
    // over: once the page and everything it loads are in, or right after loadFailed. A load the app
    // starts from loadFailed gets its own pair, and the failed one gets no loadFinished.
    std::function<void()> loadStarted;
    std::function<void()> loadFinished;
    // The main frame's page didn't load, or its load was stopped, a stop for the next page's load
    // included.
    std::function<void(const std::string& url, const std::string& error)> loadFailed;
    // A message the page printed with console.log and the rest. Without one, each goes to Biscotti::Log
    // (BiscottiLog.h) at the message's level.
    std::function<void(const std::string& source, unsigned line, const std::string& message)> consoleMessage;
    std::function<void(const std::string& message)> alert;
    // A text field on the page took focus, or the one that had it lost it.
    std::function<void(const TextField&)> textFieldFocused;
    std::function<void()> textFieldBlurred;
    // Provisional.
    // A tap, a click that came as Pointer::Down and Pointer::Up, on the text field that already has
    // focus, with nothing taking or losing focus in between. The field keeps focus after its keyboard
    // closes, so this is the only report that a tap on it wants the keyboard back. It's the app's call
    // whether one is up already. Unset, textFieldFocused gets it in its place. `KEYBOARD_REOPEN=0` in
    // env.txt turns it off. Focus a page gives a field by itself isn't reported here or opened
    // by it.
    std::function<void(const TextField&)> textFieldTapped;
    // Provisional.
    // The page called window.wiiu.exit(): it wants the app to leave for the Wii U Menu. It comes on
    // the thread that runs the engine, inside the page's script, so the app notes it and answers
    // from its own loop, through ProcUI's shutdown. Setting it gives pages with window.wiiu an
    // exit(), and capabilities.exit is true. Unset, they have neither.
    std::function<void()> exitRequested;
    // Provisional.
    // window.wiiu.trailer, for an app that resolves YouTube trailers itself: the page's resolve,
    // step and cancel as TrailerBridge.h's JSON { op, request, videoId, why }, on the thread that
    // runs the engine, inside the page's script, so the app answers later with a "wiiutrailer"
    // event through View::runJavaScript. Setting it gives pages with window.wiiu trailer, and
    // capabilities.trailer. Unset, they have neither.
    std::function<void(const std::string&)> trailer;
    // Provisional.
    // window.wiiu.chat, for an app with its own chat screen on the GamePad. chatStart is the page
    // asking for that screen, true when the app put it up; chatUpdate is the channel it shows, as
    // JSON { channel, login, game, title, tags, viewers, uptime, live, avatar } or "null" once the page leaves it. Both
    // come on the thread that runs the engine, inside the page's script. Setting both gives pages
    // with window.wiiu chat, and capabilities.chat. Unset, they have neither. chatMessages is
    // optional: the page's chat messages as ChatBridge.h's JSON array, on the same thread.
    std::function<bool()> chatStart;
    std::function<void(const std::string&)> chatUpdate;
    std::function<void(const std::string&)> chatMessages;
    // Optional too: the emote list as ChatBridge.h's JSON { list, emotes, reason }, same thread.
    std::function<void(const std::string&)> chatEmotes;
    // Optional too: why the page's last chat message was refused, as plain text, same thread.
    std::function<void(const std::string&)> chatNotice;
};

// Provisional.
// What window.wiiu.sound asks of the app: its UI sounds by name, and a mute for the page's own
// reasons. Calls come on the thread that runs the engine, inside the page's script.
class Sounds {
public:
    virtual ~Sounds() = default;
    // The names play() knows, in capabilities.sound.
    virtual std::vector<std::string> names() = 0;
    // Plays one. False for a name it doesn't know, or one that didn't start.
    virtual bool play(const std::string& name) = 0;
    // Plays one to target, "tv", "remote" or "both", with channel 0 to 3 or -1 for the remote that
    // holds the pointer. An app with no remote speakers plays "tv" only.
    virtual bool play(const std::string& name, const std::string& target, int)
    {
        return target == "tv" && play(name);
    }
    // The channels whose speaker is on now, a bit each.
    virtual uint8_t speakers() { return 0; }
    // The page's mute. Each new page starts with it off.
    virtual void setMuted(bool) = 0;
};

// Provisional.
// One connected remote, as window.wiiu.input.remotes() hands it to the page.
struct RemoteInfo {
    int channel { 0 };
    // "remote", "nunchuk", "classic" or "pro".
    std::string kind;
    // 0 to 4, -1 unknown.
    int battery { -1 };
    bool charging { false };
    bool rumble { false };
    // A speaker the app can play to, on or not yet.
    bool speaker { false };
};

// Provisional.
// What window.wiiu.input asks of the app: its remotes and their motors.
class Remotes {
public:
    virtual ~Remotes() = default;
    // The remotes connected now.
    virtual std::vector<RemoteInfo> list() = 0;
    // The patterns rumble() knows by name, in capabilities.input and wiiu.input.patterns.
    virtual std::vector<std::string> patterns() = 0;
    // channel 0 to 3, -1 for the remote holding the pointer. A pattern by name, or with pattern
    // empty, count pulses of on then off milliseconds. True when the motor took it.
    virtual bool rumble(int channel, const std::string& pattern, int on, int off, int count) = 0;
};

// Provisional.
// What window.wiiu.idle asks of the app: its screensaver's state, the page's hold and the card the
// screensaver shows. Calls come on the thread that runs the engine, inside the page's script.
class Idle {
public:
    virtual ~Idle() = default;
    // "active" or "screensaver".
    virtual std::string state() = 0;
    // The page's hold on the screensaver, which the app caps.
    virtual void keepAwake(bool on) = 0;
    // What the screensaver's card shows. A new one never wakes the screen.
    virtual void setCard(const std::string& title, const std::string& artist, const std::string& album, const std::string& artUrl) = 0;
};

class Tab;

} // namespace Biscotti

namespace WebKit {
class WebPage;
}

namespace Biscotti {

// Public.
class View {
public:
    // With pixels, the page paints there: width by height 32-bit ARGB, stride bytes a row, memory
    // that has to outlive the View. It lets an app paint straight into memory its GPU reads.
    // Without, the View paints into memory of its own.
    View(int width, int height, ViewClient&&, uint32_t* pixels = nullptr, int stride = 0);
    ~View();

    View(const View&) = delete;
    View& operator=(const View&) = delete;

    // Loads url as the app's own request, like an address typed in, so a data: URL shows in the top
    // frame. A page's own script or link going to one gets refused.
    void load(const std::string& url);
    // Shows html as the page at baseURL, with that URL's origin and cookies.
    void loadHTML(const std::string& html, const std::string& baseURL);
    // Shows html as the page at url, one that didn't load. History gets url, and a reload tries url
    // again.
    void loadErrorPage(const std::string& html, const std::string& url);
    // The agent every frame's requests and scripts get. Without one, pages get macOS Safari's.
    void setUserAgent(const std::string&);
    void runJavaScript(const std::string& script);

    // Whether what this page asks for goes through setAdFilterList's filter, on until turned off,
    // and how many requests the filter has stopped since the page's last load.
    void setAdBlocking(bool);
    unsigned blockedRequests();

    // Provisional.
    // True once, for the View whose script the memory guard stopped last, so an app told by
    // setMemoryExhaustedHandler can ask about that page and not the one in front. False for every
    // View when the stop came from a hard release with no script running, or when the page has
    // since gone; the app then uses the page that's up.
    bool stoppedScript();

    // Lays out and repaints what changed, then hands each repainted rect to copyTile. pixels is the
    // whole view, 32-bit ARGB in native byte order, stride bytes to a row. Returns whether anything
    // was repainted.
    bool paint(const std::function<void(const uint32_t* pixels, int stride, int x, int y, int width, int height)>& copyTile);

    // Provisional.
    // Whether a paint() or composite() now would have something to show: WebCore marked the view or
    // asked for a rendering update (animations and requestAnimationFrame do, once a frame), a load
    // is going, or the compositor has a draw or an animation running. False for a still page, so an
    // app loop can skip the paint and sleep longer (BISCOTTI_IDLE_SKIP, present/LoopPacing.h).
    // Engine thread.
    bool wantsFrame() const;

    // Provisional.
    // The page composited on the GPU in place of paint(): WebCore splits it into layers, each gets
    // painted when it changes, and moving, fading and clipping them happens on the GPU, CSS
    // animations and transitions included. It draws through WebCore's GL layer over GX2, which
    // startCompositing() started, into textures of the View's own. On before the first load.
    void setCompositing(bool);
    // Provisional.
    // Lays out, paints the layers that changed and composites the page into the next of the View's
    // two textures. Returns whether it drew: something changed or an animation is running, and
    // textureShown() said the screen has shown the last texture drawn, so the other one is free.
    bool composite();
    // Provisional.
    // The texture the last composite() drew, the view's size, RGBA and premultiplied, or null
    // before the first. It stays as it is until textureShown() says the GPU is done with it.
    const GX2Texture* compositedTexture();
    // Provisional.
    // The app's screen drew texture in a frame the GPU is done with at gpuTimestamp, a GX2 one, for
    // each frame. The View doesn't draw into that texture again until then.
    void textureShown(const GX2Texture*, uint64_t gpuTimestamp);
    // Internal.
    // What the last composite() that drew cost: milliseconds in the update (layout, the rendering
    // update and the layers taking what changed), in painting the layers that changed and in drawing
    // them, the CPU's side of it; the tiles and pixels painted, and how often a texture write had to
    // wait for the GPU; the layers drawn, how many of them paint content, and the biggest of those;
    // and the layers painted, how many of them whole and how many new or at a new size, and the
    // biggest single paint with the size of its layer. With WEBKIT_PAINT_SPLIT the paint's parts in
    // milliseconds: making the tiles' buffers, walking the layers and painting them (with record,
    // recording that and replaying it, and the replays' glyph runs) and the operations recorded.
    // The texture writes' parts are there either way: waiting for the GPU or untiling, copying
    // the rows and flushing them. Then the tiles painted straight into their textures and through
    // a buffer, the tiles painted in the view and near it, and the ones near it left waiting for a
    // later composite. paintedTiles counts image layers' uploads too; the two tile counts don't.
    struct CompositeCosts {
        double update { 0 };
        double paint { 0 };
        double draw { 0 };
        unsigned paintedTiles { 0 };
        unsigned long long paintedPixels { 0 };
        unsigned gpuWaits { 0 };
        unsigned layers { 0 };
        unsigned paintingLayers { 0 };
        int biggestLayerWidth { 0 };
        int biggestLayerHeight { 0 };
        unsigned layersPainted { 0 };
        unsigned wholeLayersPainted { 0 };
        unsigned newOrResizedLayersPainted { 0 };
        int biggestPaintWidth { 0 };
        int biggestPaintHeight { 0 };
        int biggestPaintLayerWidth { 0 };
        int biggestPaintLayerHeight { 0 };
        double paintAlloc { 0 };
        double paintWalk { 0 };
        double paintRecord { 0 };
        double paintReplay { 0 };
        double paintGlyphs { 0 };
        unsigned paintOperations { 0 };
        double uploadWait { 0 };
        double uploadCopy { 0 };
        double uploadFlush { 0 };
        unsigned tilesInPlace { 0 };
        unsigned tilesThroughBuffer { 0 };
        unsigned tilesInView { 0 };
        unsigned tilesNearView { 0 };
        unsigned tilesWaiting { 0 };
        // The GL layer's draws over the paint and the draw, and the context states it set.
        unsigned draws { 0 };
        unsigned contextStates { 0 };
        // The name WebCore gave that layer: its renderer, and the element's id or class.
        std::string biggestPaintLayerName;
    };
    // Internal.
    CompositeCosts lastCompositeCosts() const;

    // Each returns whether the page used the input. Pointer positions are in view pixels.
    bool key(Key, bool down);
    bool pointer(Pointer, int x, int y);
    bool scroll(int deltaX, int deltaY);
    // A scroll at the finger: the scroller under it moves, and the page around it once it can't.
    bool scroll(int deltaX, int deltaY, const ScrollAt&);
    // Provisional.
    // Whether the page wants a touch at x, y as the mouse instead of a drag that scrolls: the
    // element there, or one around it, has touch-action: none or a data-gamepad-raw attribute.
    bool wantsRawPointer(int x, int y);

    // Types text over whatever the focused text field holds, so the page gets the input events
    // typing sends. Returns false when no text field has focus.
    bool setTextFieldValue(const std::string& text);
    // The text field with focus as it stands now. False when no text field has focus.
    bool focusedTextField(TextField&);
    // Provisional.
    // Whether OK on the keyboard sends Enter once committed is in the field: the field's own
    // enterOnOk, and with KEYBOARD_OK_GO on (the default) only when something was typed.
    static bool okSendsEnter(bool fieldEnterOnOk, const std::string& committed);
    // Provisional.
    // The Enter for OK, as a go. A keydown and a keyup with key code 13 and no typed character, so
    // the page's handlers run and a textarea gets no line break. An input, which a real Enter
    // submits through its keypress, also gets the character. A page that handled the keydown gets
    // nothing more, and a textarea in a form the page left alone submits the form the way an
    // input's Enter does. KEYBOARD_OK_GO=0 sends a full key press to every field instead.
    bool enterForOk();

    // Puts player on the pages this View loads from origins (scheme://host[:port]) as
    // window.wiiu.player, from the next load on. nullptr takes it off the page that has it. The
    // View doesn't own player, which has to outlive it or be taken off first. A page with the
    // player can have it fetch any URL and read the start of a failed answer, so origins should
    // only name pages the app trusts.
    void setPlayer(Player*, const std::vector<std::string>& origins);

    // Gives pages from origins window.wiiu without the player, from the next load on: its version,
    // capabilities and has(), which pages setPlayer names get too. Other pages get no window.wiiu.
    // "file://" counts only for pages under /vol/content or a folder trustLocalFolder named.
    void setBridgeOrigins(const std::vector<std::string>& origins);

    // Provisional.
    // Gives the pages that get window.wiiu window.wiiu.discovery, from the next load on, which can
    // send a UDP probe of their own to these ports on 255.255.255.255 and the console's subnet
    // broadcast address and hear the answers. Empty, as it starts, leaves it out. A page with it can
    // ask the LAN who answers on these ports, so ports should only name services the app looks for.
    void setDiscovery(const std::vector<uint16_t>& ports);

    // Provisional.
    // Gives the pages that get window.wiiu window.wiiu.wake, from the next load on, which can send
    // a Wake-on-LAN magic packet to port 7 or 9 on 255.255.255.255 or the console's subnet
    // broadcast address, ten a minute at most, and read the console's address, mask and broadcast
    // address. Off, as it starts, leaves it out. A page with it can wake any machine on the
    // console's network whose MAC it knows, so the app should only name pages it trusts as bridge
    // origins.
    void setWake(bool on);

    // Provisional.
    // Gives the pages that get window.wiiu window.wiiu.community, from the next load on, which can
    // open the console's Miiverse post screen with a text the page prepared and learn whether the
    // user posted it, backed out or hit a failure, one post at a time and 60 s apart at most. The
    // user writes and confirms in the system's own screen; the page never sees an id, a key or a
    // token. The environment's WEBKIT_COMMUNITY_* values (see Community.h) override the Config
    // field by field. A Config with no title id, no access key or no community on any revival, as
    // it starts, leaves it out, and so does WEBKIT_COMMUNITY=0. The Config has no defaults: the
    // community and the title id and access key come from whoever runs the revival.
    void setCommunity(const Community::Config&);

    // Provisional.
    // Gives the pages that get window.wiiu window.wiiu.connect, from the next load on, which can
    // read the driver's snapshot and events and send it commands. nullptr takes it off. The View
    // doesn't own the driver, which has to outlive it or be taken off first. A page with it can
    // forget the account the app is signed in to, so the app should only name pages it trusts as
    // bridge origins.
    void setConnect(Connect::Driver*);

    // Provisional.
    // Gives every page this View loads window.wiiu.videoplayer, from the next load on, whatever its
    // origin, as the Wii U browser gives it to any page: viewMode, which reads and sets which
    // screens the full-screen player is on, and end(), which closes it. A page not named by
    // setPlayer or setBridgeOrigins gets a window.wiiu with that and nothing else. WEBKIT_VIDEOPLAYER=0
    // in the environment leaves it out. nullptr takes it off. The View doesn't own the driver, which
    // has to outlive it or be taken off first.
    void setVideoMode(VideoMode::Driver*);
    // Provisional.
    // Gives the pages that get window.wiiu window.wiiu.sound, from the next load on, which plays
    // sounds's UI sounds by name and mutes them for the page. nullptr takes it off. The View doesn't
    // own sounds, which has to outlive it or be taken off first.
    void setSounds(Sounds*);

    // Provisional.
    // Gives the pages that get window.wiiu window.wiiu.input, from the next load on, which lists
    // remotes's remotes and runs their motors. nullptr takes it off. The View doesn't own remotes,
    // which has to outlive it or be taken off first.
    void setRemotes(Remotes*);
    // Provisional.
    // Gives the pages that get window.wiiu window.wiiu.idle, from the next load on, which reads
    // idle's screensaver state, holds the screensaver off and sets its card. nullptr takes it off.
    // The View doesn't own idle, which has to outlive it or be taken off first.
    void setIdle(Idle*);
    // Gives the pages that get window.wiiu window.wiiu.cookies, from the next load on: clearHost(),
    // which deletes a host's cookies, HttpOnly ones too, local storage and cache entries, and
    // signInAllowed(). Off by default.
    void setCookieControl(bool);

    // Provisional.
    // The app calls this on the thread that runs the engine when Idle::state() changes. The page's
    // window.wiiu.idle.onchange runs and window gets a "wiiuidle" event with detail.state.
    void idleChanged();

    // Provisional.
    // What a tap at x, y in view pixels presses: a link, a button, a clickable input, an element
    // with a pressable role or cursor: pointer (Pressable.h has the rule). The same nonzero number
    // for the same element while the page lasts, 0 for nothing pressable.
    uint64_t pressableAt(int x, int y);

    // Provisional.
    // What the app hands this View from the GamePad, for window.wiiu.capabilities.gamepad. Nothing
    // until the app says, and a page loaded before it's said sees nothing.
    struct Input {
        // Touches on the GamePad's screen, as pointer events.
        bool touch { false };
        // Its buttons, as keys.
        bool buttons { false };
        // Its sticks, as scrolling or keys.
        bool sticks { false };
    };
    // Provisional.
    void setInput(const Input&);

    // Provisional.
    // What the app does with the GamePad's buttons and sticks, for window.wiiu.gamepad, which pages
    // that get window.wiiu get from the next load on while setMapping or releaseKeys is set.
    // setMapping and releaseKeys answer the page's calls of the same names, on this thread. newPage
    // comes as each new window object is made, so the app can put its own table back.
    struct GamePad {
        std::function<bool(const std::string& name, const std::string& action)> setMapping;
        std::function<void(bool toApp)> releaseKeys;
        std::function<void()> newPage;
    };
    // Provisional.
    void setGamePad(GamePad);
    // Provisional.
    // A button the app took from the GamePad, by the name window.wiiu.gamepad gives it, with its
    // VPAD bit, for the page's buttondown and buttonup.
    void gamePadButton(const char* name, uint32_t bit, bool down);
    // Provisional.
    // The sticks, -1 to 1 with up and right positive, once a loop, for the page's stick events.
    void gamePadSticks(float leftX, float leftY, float rightX, float rightY);

    // The content box of the element the page attached the player to, in view pixels, which the
    // page leaves see-through for video drawn under it. False while nothing's attached or the box
    // isn't laid out. Right after paint() it matches what was painted. While the View composites
    // it's the box the last composite() cleared, which follows animations the GPU runs, and false
    // when that was none or the box only got cleared inside a group drawn apart first.
    bool videoRect(int& x, int& y, int& width, int& height);

    // Provisional.
    // Lines naming what the page's last load waited on: counts, the loads still running, the
    // longest and the last to finish, by host and path with no query.
    std::vector<std::string> slowLoadReport();

private:
    struct Impl;
    Impl* m_impl;

    // For BiscottiBrowsing.h's Tab, which works on the page underneath.
    friend class Tab;
    WebKit::WebPage& page();
};

} // namespace Biscotti

// The engine's measurements and test hooks come only with BISCOTTI_WITH_INTERNAL defined. Code that uses
// them includes BiscottiInternal.h itself.
#ifdef BISCOTTI_WITH_INTERNAL
#include "BiscottiInternal.h"
#endif
