/*
 * What a browser needs from the engine on top of Biscotti.h: history, tabs, the page's TLS state
 * and certificate, the dialogs a page can raise, <select> lists, hit tests for a context menu,
 * zoom, focus for the D-pad, saved logins and site data. A Tab is a View with all of that. Like
 * Biscotti.h, only standard types cross this line, and every call comes on the thread that drives
 * the Views, as does every callback.
 *
 * Each declaration's comment starts with how settled it is, as in Biscotti.h.
 */

#pragma once

#include "Biscotti.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Biscotti {

class Tab;

// Public.
struct Rect {
    int x { 0 };
    int y { 0 };
    int width { 0 };
    int height { 0 };
};

// Public.
// How far the page in a Tab can be trusted, for the lock in an address field.
enum class Security {
    // Not over HTTPS.
    None,
    // Over HTTPS, with a certificate that checked out and nothing on the page over plain HTTP.
    Secure,
    // Over HTTPS, but part of the page came over plain HTTP.
    InsecureContent,
    // Over HTTPS with a certificate that didn't check out, let through with allowCertificate().
    Unverified,
};

// Public.
struct Certificate {
    // Each the way OpenSSL writes a name out, CN first.
    std::string subject;
    std::string issuer;
    // The last certificate in the chain the server sent.
    std::string root;
    // Seconds since 1970, UTC.
    int64_t notBefore { 0 };
    int64_t notAfter { 0 };
    // OpenSSL's verdict on the chain, 0 when it checked out, and what that number means.
    int error { 0 };
    std::string errorText;
};

// Public.
struct PopupItem {
    enum class Kind {
        Option,
        // A group's label, which can't be chosen.
        Group,
        Separator,
    };
    Kind kind { Kind::Option };
    std::string text;
    bool enabled { true };
};

// Public.
// A <select> list the page opened, for the app to draw and answer with Tab::choosePopupItem.
struct Popup {
    // The <select> box in view pixels.
    Rect box;
    std::vector<PopupItem> items;
    // The item chosen now, -1 for none.
    int selected { -1 };
};

// Public.
// What's under a point, for a context menu. The URLs are absolute and empty when there's none.
struct HitTest {
    std::string link;
    std::string linkText;
    std::string image;
    std::string media;
    bool video { false };
    bool editable { false };
    // Over text the user selected.
    bool selection { false };
};

// Provisional.
// The shape of MediaElement and what mediaCommand() does. It goes up when a field goes away or
// comes to mean something else, so an app built against another engine can tell.
constexpr int kMediaElementsVersion = 2;

// Provisional.
// One variant of a stream with several, as the playlist lists it.
struct MediaQuality {
    // The playlist's NAME, empty when it gives none.
    std::string name;
    unsigned width { 0 };
    unsigned height { 0 };
    unsigned bandwidth { 0 };
    double frameRate { 0 };
};

// Provisional.
// A subtitles or captions track, as its element or the stream names it.
struct MediaTrack {
    std::string label;
    // BCP 47, empty when the page gives none.
    std::string language;
};

// Provisional.
// A WebVTT cue showing now, with its settings as the cue's own getters read them.
struct MediaCue {
    // The cue's text with its tags, <b>, <i>, <u>, <c.class>, <v name>, <lang>, <ruby> and timestamps.
    std::string text;
    // line: a line number with snapToLines, a percentage of the height without, NaN for auto.
    double line { NAN };
    bool snapToLines { true };
    // lineAlign: 0 start, 1 center, 2 end.
    int lineAlign { 0 };
    // position: a percentage of the width, NaN for auto.
    double position { NAN };
    // positionAlign: 0 line-left, 1 center, 2 line-right, 3 auto.
    int positionAlign { 3 };
    // size: a percentage of the width.
    double size { 100 };
    // align: 0 start, 1 center, 2 end, 3 left, 4 right.
    int align { 1 };
    // vertical rl or lr.
    bool vertical { false };
    double startTime { 0 };
};

// Provisional.
// A <video> or <audio> element on the page, for an app that draws the controls over it itself. The
// engine draws none.
struct MediaElement {
    // The element's own for as long as the app runs, for mediaCommand().
    uint64_t id { 0 };
    // Its content box in view pixels, empty while it isn't laid out. <audio> is hidden in a page
    // with the console browser's style sheet, so its box is empty there.
    Rect box;
    // The box is laid out, visible (not visibility hidden) and inside the page view, so the element
    // has an area on screen a player could play in.
    bool shown { false };
    // The box is inside the page view, visible or not.
    bool inViewport { false };
    // The element has a renderer, so it is in the page's layout at all (display none has none).
    bool rendered { false };
    // No style or layout was pending when the box was read.
    bool settled { true };
    // The element is the one of a media document, a page that is a video or sound file by itself.
    bool mediaDocument { false };
    bool video { false };
    // The page asked for controls: the controls attribute, or script turned off.
    bool controls { false };
    // The page's playsinline or webkit-playsinline attribute.
    bool playsInline { false };
    // This <video> has the screen, so its box shows the video under the page.
    bool screen { false };
    // The page's fullscreen element is this one or holds it.
    bool fullscreen { false };
    // The page's fullscreen element holds the video rather than being it, the way a web player that
    // draws its own controls and captions over the picture goes full screen.
    bool fullscreenAround { false };
    bool paused { true };
    bool ended { false };
    bool seeking { false };
    // HTMLMediaElement's readyState, 0 to 4, and networkState, 0 to 3.
    int readyState { 0 };
    int networkState { 0 };
    // MediaError's code, 1 aborted, 2 network, 3 decode, 4 not supported, or 0 for none.
    int error { 0 };
    bool hasVideo { false };
    bool hasAudio { false };
    // The picture's size, 0 until it's known and for <audio>.
    int videoWidth { 0 };
    int videoHeight { 0 };
    // In seconds. duration is NaN until it's known and infinity for live.
    double currentTime { 0 };
    double duration { NAN };
    // Where the buffered range that holds currentTime ends, currentTime when none does.
    double bufferedEnd { 0 };
    // A stream with variants has one above the one playing, for the HQ button.
    bool qualityUp { false };
    // A stream's variants in the playlist's order, empty for one with fewer than two, the one
    // playing, -1 before there is one, and whether the player picks them by bandwidth.
    std::vector<MediaQuality> qualities;
    int quality { -1 };
    bool autoQuality { true };
    // The fastest playbackRate the element plays at, 0 when it plays every rate at 1: live, before
    // a load, or with PLAYER_RATE=0 in env.txt. Up to 2, lower for a video the decoder can't keep
    // up with at 2, and lower again once it falls behind.
    double maxRate { 0 };
    // The element's playbackRate, which is what plays once the engine has lowered one it can't.
    double rate { 1 };
    // The element's subtitles and captions tracks, the index among them of the one showing, -1 for
    // none, and the cues it shows now. Chapters, descriptions and metadata tracks don't count.
    int captionTracks { 0 };
    int captionTrack { -1 };
    // Their labels and languages, in the same order.
    std::vector<MediaTrack> captionInfo;
    std::vector<MediaCue> cues;
    // The media's audio tracks by name and language, for a stream's audio renditions or a file's
    // tracks, empty with fewer than two, and the index of the one playing.
    std::vector<MediaTrack> audioInfo;
    int audioTrack { -1 };
    // The element's loop attribute.
    bool loop { false };
    // The page's data-wiiu-playlist on the element, empty for none. Elements with the same name are
    // a list in the order they were made.
    std::string playlist;
    // The page's navigator.mediaSession has a previoustrack or nexttrack handler.
    bool sessionPrevious { false };
    bool sessionNext { false };
    // And a seekto, seekbackward or seekforward handler.
    bool sessionSeekTo { false };
    bool sessionSeekBack { false };
    bool sessionSeekForward { false };
};

// Provisional.
enum class MediaCommand {
    Play,
    Pause,
    Seek,
    // Around the seeks of a drag on a timeline: a playing element holds still in between without
    // turning paused, and ended stays paused after.
    BeginScrub,
    EndScrub,
    // The HQ button: the stream's next variant up. seconds means nothing.
    Quality,
    // The element's playbackRate, which seconds carries: R held asks for 2 and letting go for 1.
    // It plays at the rate the engine gives it, which can be less.
    Rate,
    // A CC button: seconds is the index among the subtitles and captions tracks to show, -1 for
    // none. The others of those kinds go disabled, as a track picked by script does.
    Captions,
    // A menu's pick of a variant: seconds is the index into qualities, -1 for the player's own pick.
    SetQuality,
    // A menu's pick of an audio track: seconds is the index into audioInfo.
    SetAudio,
    // The loop attribute: seconds 1 sets it, 0 takes it off.
    Loop,
    // The page's navigator.mediaSession previoustrack or nexttrack handler. False when it has none.
    PreviousTrack,
    NextTrack,
    // The page's navigator.mediaSession seekto handler, with seconds as seekTime. False when it has none.
    SessionSeekTo,
    // Its seekbackward handler for a negative seconds and its seekforward handler for a positive one,
    // with the size of seconds as seekOffset. False when it has none.
    SessionSeekBy,
};

// Provisional.
// What the user did for a mediaCommand(), for the log.
enum class MediaInput {
    Touch,
    Button,
};

// Provisional.
// The element a page put in fullscreen with the Fullscreen API.
struct FullscreenElement {
    // Its box in view pixels, the whole view once WebCore's style for it applies.
    Rect box;
    // The <video> it is, or the one inside it with the screen, 0 for neither.
    uint64_t media { 0 };
};

// Public.
struct TabClient {
    // canGoBack() or canGoForward() may have changed.
    std::function<void()> historyChanged;
    // How far the load has got, 0 to 1, starting over with each load.
    std::function<void(double)> progress;
    std::function<void(Security)> securityChanged;
    // The page's icon, 32-bit ARGB in native byte order, width * 4 bytes a row.
    std::function<void(const uint32_t* pixels, int width, int height)> iconChanged;
    // The page didn't load because host's certificate didn't check out. An allowCertificate(host)
    // and a reload let it through anyway.
    std::function<void(const std::string& url, const std::string& host, const Certificate&)> certificateRejected;
    // The page at url didn't load, and error says why, with curl's error number in curlError when
    // curl failed it and 0 otherwise. Not for a certificate that didn't check out, which comes as
    // certificateRejected, for a load that was stopped or replaced by another, or for one handed
    // off another way, like a download.
    std::function<void(const std::string& url, const std::string& error, int curlError)> pageFailed;
    // The page at url answered with an HTTP error status, 400 or more, and no body. A body shows
    // as it is and doesn't come here. The app draws what it likes in its place.
    std::function<void(const std::string& url, int status)> httpErrorEmpty;
    // The page opens a window, from script or a link with a target. The app makes a Tab for it and
    // returns it, and the engine loads url there. nullptr turns it down.
    std::function<Tab*(const std::string& url)> newWindow;
    // Provisional.
    // newWindow with what the engine knows about the request: userGesture is true when a tap, a
    // click or a key is behind it and false for a timer or a load, and askerVisible is whether the
    // page asking is the Tab showing (setVisible). Returns the Tab for the window or nullptr to turn
    // it down. When this is set the engine calls it and leaves newWindow alone; an app that sets
    // only newWindow gets every request.
    std::function<Tab*(const std::string& url, bool userGesture, bool askerVisible)> newWindowFor;
    // The page called window.close(). The app closes the Tab when it likes, not from inside this
    // call, since the page's script is still on the stack. Unset, nothing happens.
    std::function<void()> windowClosed;

    // The page waits for these to return. An app whose UI runs on another thread can block here
    // until the user answers.
    std::function<bool(const std::string& message)> confirm;
    // Provisional.
    // The page has unsaved work and its beforeunload handler asks whether to leave, on a load, Back
    // or a Tab closing. true lets the page go, false keeps it. WebCore asks once per navigation,
    // and only for a page the user has touched. Unset, the page leaves without asking. Same blocking
    // rules as confirm. WEBKIT_BEFOREUNLOAD=0 in the environment turns the question off for every
    // Tab.
    std::function<bool(const std::string& message)> leaveSite;
    // false for Cancel, otherwise the text the user entered in result.
    std::function<bool(const std::string& message, const std::string& defaultText, std::string& result)> prompt;
    // A script has run past setScriptTimeLimit's limit. true stops it; false lets it run for
    // another limit.
    std::function<bool()> scriptRunningLong;

    // The app answers these when it likes, with the Tab call each names.
    // A server or a proxy wants a user name and password: authenticate() or cancelAuthentication().
    std::function<void(const std::string& host, const std::string& realm, bool proxy)> authenticationRequested;
    // Going back to or reloading a page that answered a form would send the form again:
    // resubmitForm().
    std::function<void()> formResubmissionRequested;
    // A <select> list opened: choosePopupItem().
    std::function<void(const Popup&)> popupOpened;
    // The page closed the list before the app answered, and the answer isn't wanted any more.
    std::function<void()> popupClosed;

    // What the engine turns down, for the app to say so.
    std::function<void()> fileChooserRefused;
    // Provisional.
    // fileChooserRefused with the types the file input takes: its accept list, MIME types and
    // extensions joined with commas ("image/png,.jpg"), empty when the input names none. When this
    // is set the engine calls it and leaves fileChooserRefused alone.
    std::function<void(const std::string& accept)> fileChooserRefusedFor;
    std::function<void(const std::string& url)> downloadRefused;
    // Provisional.
    // downloadRefused with the response's MIME type, empty when it has none. Same rule: set, it
    // replaces downloadRefused.
    std::function<void(const std::string& url, const std::string& mimeType)> downloadRefusedFor;
    // A PDF for the top frame. Unset, a PDF goes the way of any other type.
    std::function<void(const std::string& url)> pdfRefused;

    // A field of a login form took focus, and fillLogin() can put a saved login in. origin is the
    // form's own document's, scheme://host with :port when it isn't the scheme's default, so a form
    // in a frame gets its frame's. It's "null" for an opaque origin, such as a sandboxed frame's.
    std::function<void(const std::string& origin)> loginFormFocused;
    // A login form went off with a user name and password, for the app to offer to save them. origin
    // is as for loginFormFocused.
    std::function<void(const std::string& origin, const std::string& user, const std::string& password)> loginSubmitted;

    // Provisional.
    // A page's element went fullscreen or came out of it, and fullscreenElement() says which. Set,
    // the Tab's pages have the Fullscreen API, a <video>'s webkitEnterFullscreen() with it, and the
    // element fills the view the way WebCore's style sheet lays it out. Unset, they have none of it.
    // WEBKIT_FULLSCREEN=0 in the environment leaves it out either way.
    std::function<void(bool)> fullscreenChanged;
};

// Public.
class Tab {
public:
    // pixels and stride as View's: memory the page paints into, or nullptr for the View's own.
    Tab(int width, int height, ViewClient&&, TabClient&&, uint32_t* pixels = nullptr, int stride = 0);
    ~Tab();

    Tab(const Tab&) = delete;
    Tab& operator=(const Tab&) = delete;

    // Loading, painting and input go through the View.
    View& view();

    std::string url();
    std::string title();
    bool canGoBack();
    bool canGoForward();
    void goBack();
    void goForward();
    void reload();
    void stop();
    // Provisional.
    // Runs the page's beforeunload handler for a Tab the app is about to close, the question a load
    // or Back asks through leaveSite. False when the user keeps the page. True when it can go,
    // including when the app has no leaveSite.
    bool mayClose();

    Security security();
    // The certificate the page's own URL came with. False when it didn't come over HTTPS.
    bool certificate(Certificate&);
    // Lets host through for the rest of the session however its certificate checks out, in every
    // Tab. A reload then loads what was turned down.
    void allowCertificate(const std::string& host);

    // A hidden Tab runs its timers and animations slowly, and the app stops painting it. A Tab shown
    // again repaints all of it, so Tabs can share one pixel buffer when the app only paints the one
    // showing.
    void setVisible(bool);

    void authenticate(const std::string& user, const std::string& password);
    void cancelAuthentication();
    void resubmitForm(bool send);
    // An index into the Popup's items, or -1 to close it with nothing chosen.
    void choosePopupItem(int index);

    HitTest hitTest(int x, int y);
    // Provisional.
    // What a touch at a point in view pixels lands on: a link, a form control or neither, and the
    // element's box in view pixels, for the app to draw its own marks around.
    enum class Pointed { None, Link, Control };
    Pointed pointedAt(int x, int y, Rect&);
    std::string selectedText();
    // Selects the word at a point in view pixels, or with extend, from the word the last call without
    // it selected to the one at the point, whichever comes first. False when there's no text there
    // that can be selected, like a link's or a field's, or with extend, nothing selected to run from.
    bool selectAt(int x, int y, bool extend);
    // Takes the selection selectAt() made, or the main frame's, off the page.
    void clearSelection();

    // Find on the page, ignoring case. findCount() outlines every match in the page and its frames and
    // says how many there are, up to 999. findNext() selects and scrolls to the one after the selection,
    // or the one before it, wrapping at the ends; false when there is none. clearFind() takes the outlines
    // and the selection off.
    unsigned findCount(const std::string& text);
    bool findNext(const std::string& text, bool forward);
    void clearFind();

    // Page zoom lays the page out again at that size, text zoom only the text. 1 is neither.
    void setZoom(double page, double text);
    double pageZoom();
    double textZoom();
    // Magnifies the page with no new layout, around a point in view pixels.
    void setScale(double scale, int x, int y);
    double scale();
    // The block under a point in view pixels, for a double tap to zoom into.
    bool blockAt(int x, int y, Rect&);
    // How far the main frame scrolls and where it is, in view pixels at the page's scale: the part
    // showing, x and y counted from where it can't scroll back any further, and the whole page's
    // size. False while the page has no view.
    struct ScrollState {
        Rect visible;
        int contentWidth { 0 };
        int contentHeight { 0 };
    };
    bool scrollState(ScrollState&);

    // The D-pad's arrow keys move focus between links and fields, the nearest one that way, in
    // place of scrolling. Links take focus from Tab too while it's on.
    void setSpatialNavigation(bool);
    // How many pages back and forward keeps, the one showing among them, the oldest going first. 100
    // until it's set.
    void setHistoryLength(int pages);
    // The element with focus, in view pixels, for the app to draw its own frame around. False when
    // nothing on the page has focus.
    bool focusedRect(Rect&);

    // Whether a field of the login form loginFormFocused reported has focus, and the form's origin.
    // The report comes once for a form, so this is for a field picked after it.
    bool loginFieldFocused(std::string& origin);

    // Fills the login form whose field has focus.
    void fillLogin(const std::string& user, const std::string& password);

    // Provisional.
    // Every media element in the page and its frames, oldest first. Empty with
    // WEBKIT_MEDIA_CONTROLS=0 in the environment.
    std::vector<MediaElement> mediaElements();
    // Provisional.
    // Plays, pauses or seeks to seconds the element with that id, the way its own controls would, so
    // each command counts as the user's gesture. Logs each one but the seeks of a scrub, which its
    // end sums up. False when the element is gone.
    bool mediaCommand(uint64_t id, MediaCommand, double seconds = 0, MediaInput from = MediaInput::Touch);
    // Provisional.
    // Tells the element with that id its video mode is over, as the Wii U browser's player does when
    // it closes: it hears wiiu_videoplayer_end, which doesn't bubble. For the app to call as its
    // full-screen player closes, and whatever pages the element is in, since the event is the
    // element's and not window.wiiu's. False when the element is gone.
    bool videoPlayerEnded(uint64_t id);

    // Provisional.
    // The element the page has in fullscreen. False when there's none.
    bool fullscreenElement(FullscreenElement&);
    // Provisional.
    // Takes the page out of fullscreen, which it hears about as it would from its own
    // exitFullscreen().
    void exitFullscreen();

private:
    struct Impl;
    Impl* m_impl;
};

// Public.
// Every cookie in every Tab.
void deleteCookies();
// Public.
// Web storage, IndexedDB, and what the engine keeps from earlier loads, in memory and in its disk
// cache. Cookies stay.
void deleteStoredData();
// Public.
// Cookies and everything deleteStoredData() takes.
void deleteSiteData();
// Provisional.
// What deleteHostData took. cookies is -1 when the host isn't a name it takes.
struct HostDataDeleted {
    int cookies { 0 };
    int storageOrigins { 0 };
    int memoryOrigins { 0 };
    int cacheEntries { 0 };
};
// Provisional.
// Cookies, HttpOnly ones too, local storage, and the memory and disk cache's entries for host and
// its subdomains. host is a name of two labels or more with no scheme, port or path; anything else
// takes nothing.
HostDataDeleted deleteHostData(const std::string& host);
// Provisional.
// Whether a sign-in page may load: not while WEBKIT_CURL_VERBOSE sends every request to the log.
bool signInAllowed();
// Public.
// An HTTP proxy for every request after this, with a user name and password if it asks. An empty
// host goes straight out again.
void setProxy(const std::string& host, unsigned port, const std::string& user, const std::string& password);
// Public.
// BCP 47 tags, the most wanted first, for Accept-Language. navigator.language and
// navigator.languages get the first alone, since WebCore shows pages no more than that. Never
// called, they're en-US.
void setLanguages(const std::vector<std::string>&);
// Public.
// How long a script may run before TabClient::scriptRunningLong. 0, the default, never asks.
void setScriptTimeLimit(double seconds);

} // namespace Biscotti
