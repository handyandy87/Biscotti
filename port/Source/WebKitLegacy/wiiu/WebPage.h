#pragma once
#include <wtf/RefPtr.h>
#include <wtf/HashSet.h>
#include <wtf/Vector.h>
#include <wtf/CompletionHandler.h>
#include <WebCore/PageIdentifier.h>
#include <WebCore/Color.h>
#include <WebCore/GraphicsTypes.h>
#include <WebCore/FindOptions.h>
#include <WebCore/LengthBox.h>
#include <WebCore/SelectionData.h>
#include <WebCore/DragImage.h>
#include <WebCore/InspectorOverlay.h>
#include <WebCore/ExceptionOr.h>
#include <WebCore/PlatformKeyboardEvent.h>
#include <WebCore/PlatformMouseEvent.h>
#include "WebViewDelegate.h"
#include "WebFrame.h"
#include "LoadWatch.h"
#include <functional>

typedef struct _cairo_surface cairo_surface_t;
struct GX2Texture;

namespace WebCore {
	class Page;
	class Frame;
	class FrameView;
    class LocalFrame;
	class IntRect;
	class KeyboardEvent;
	class ResourceError;
	class ContextMenuItem;
	class CertificateInfo;
	class AutofillElements;
	class HTMLInputElement;
	class HistoryItem;
	class PrintContext;
	class DragItem;
	class DataTransfer;
    class GraphicsLayer;
    class Storage;
    class TextureMapper;
};


namespace WebKit {

class WebPage;
class WebPageGroup;
class WebFrame;
class WebViewDrawContext;
class WebChromeClient;
class WebPageCreationParameters;
class WebDocumentLoader;
class BackForwardList;

WebCore::Page* core(WebPage *webView);
WebPage *kit(WebCore::Page* page);

WebCore::LocalFrame& mainframe(WebCore::Page& page);
const WebCore::LocalFrame& mainframe(const WebCore::Page& page);

class WebPage : public WebViewDelegate, public WTF::RefCounted<WebPage>, public WTF::CanMakeWeakPtr<WebPage>
{
    friend class WebChromeClient;
public:
    static Ref<WebPage> create(WebCore::PageIdentifier, WebPageCreationParameters&&);
    
    virtual ~WebPage();
    
    WebCore::Page *corePage();
    const WebCore::Page *corePage() const;
    static WebPage *fromCorePage(WebCore::Page *corePage);
    
    WebCore::PageIdentifier pageID() const { return m_pageID; }
    PAL::SessionID sessionID() const;
    
    void load(const char *url, bool ignoreCaches = false);
    void loadData(const char *data, size_t length, const char *url);
    // html as the page at url, one that didn't load. A reload tries url again.
    void loadErrorPage(const WTF::String& html, const WTF::URL& url);
    bool reload(const char *url);
    void stop();
    
    WebCore::CertificateInfo getCertificate(void);
    
    void run(const char *js);
    void *evaluate(const char *js, WTF::Function<void *(const char *)>&& response);
    
    void *getInnerHTML(WTF::Function<void *(const char *)>&& cb);
    void setInnerHTML(const char *html);
    
    bool goBack();
    bool goForward();
    bool canGoBack();
    bool canGoForward();
    void goToItem(WebCore::HistoryItem& item);
    
    void willBeDisposed();
    
    bool javaScriptEnabled() const;
    void setJavaScriptEnabled(bool enabled);
    
    bool adBlockingEnabled() const;
    // Requests the ad filter stopped since the main frame's last load.
    unsigned blockedRequests() const { return m_blockedRequests; }
    void countBlockedRequest() { ++m_blockedRequests; }
    void setAdBlockingEnabled(bool enabled);
    
    bool thirdPartyCookiesAllowed() const;
    void setThirdPartyCookiesAllowed(bool blocked);
    
    bool darkModeEnabled() const;
    void setDarkModeEnabled(bool enabled);
    
    bool touchEventsEnabled() const;
    void setTouchEventsEnabled(bool enabled);
    
    bool externalNetworkRequestsEnabled() const { return m_externalNetworkRequestsEnabled; }
    void setExternalNetworkRequestsEnabled(bool enabled) { m_externalNetworkRequestsEnabled = enabled; }
    
    // Memory for the page to paint into, 32-bit ARGB, stride bytes a row, for setVisibleSize to use
    // from then on in place of a surface of its own. It has to stay until the page is gone.
    void setPaintBuffer(void *pixels, const int stride) { m_paintPixels = pixels; m_paintStride = stride; }
    void setVisibleSize(const int width, const int height);
    void setScroll(const int x, const int y);
    int scrollLeft();
    int scrollTop();
    // Lays out, repaints what WebCore marked, and hands each repainted tile of the view's surface to
    // copyTile to put on screen.
    void paint(const std::function<void(cairo_surface_t *surface, const int x, const int y, const int width, const int height)>& copyTile);

    // Compositing in place of paint(): WebCore splits the page into layers, Cairo paints each one
    // into a texture when it changes, and TextureMapper puts them together on the GPU through the
    // GL layer over GX2, which the app has to have started. On before the first load.
    void setCompositing(bool);
    bool compositing() const { return m_compositing; }
    // Lays out, paints the layers that changed and composites the page into the next of two
    // textures. Returns whether it drew: something changed, or an animation is running, and the
    // screen has shown the last texture it drew, so the other one is free.
    bool composite();
    // The texture the last composite() drew, RGBA and premultiplied, or null before the first.
    const GX2Texture* compositedTexture() const;
    // The screen drew texture in a frame the GPU is done with at timestamp, a GX2 one. The next
    // composite into that texture waits for it.
    void compositedTextureShown(const GX2Texture*, uint64_t timestamp);
    // The box the last composite() cleared for the app's video, in view pixels, which follows
    // animations the GPU runs, or nothing when it cleared none.
    const std::optional<WebCore::IntRect>& compositedVideoBox() const { return m_compositedVideoBox; }
    // What the last composite() that drew cost: milliseconds in the update (layout, the rendering
    // update and the layers taking what changed), in painting the layers that changed and in drawing
    // them, the CPU's side of it; the tiles and pixels painted, and how often a texture write had to
    // wait for the GPU; the layers drawn, how many of them paint content, and the biggest of those;
    // and the layers painted, how many of them whole and how many new or at a new size, and the
    // biggest single paint with the size of its layer. With WEBKIT_PAINT_SPLIT the paint's parts in
    // milliseconds: making the tiles' buffers, walking the layers and painting them (with record,
    // recording that and replaying it, and the replays' glyph runs) and the operations recorded.
    // The texture writes' parts are there either way: waiting for the GPU or untiling, copying
    // the rows and flushing them.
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
        WTF::String biggestPaintLayerName;
    };
    const CompositeCosts& lastCompositeCosts() const { return m_lastCompositeCosts; }

    // Input from the app. Positions are in view pixels. Each returns whether the page used it.
    bool handleKeyEvent(const WebCore::PlatformKeyboardEvent&);
    bool handleMouseEvent(WebCore::PlatformEvent::Type, const WebCore::IntPoint& position, WebCore::MouseButton, int clickCount);
    bool handleWheelEvent(const WebCore::IntPoint& position, float deltaX, float deltaY);
    // As above, with a touch gesture's phase (Biscotti::ScrollPhase's order) and how long ago, in
    // ms, its sample was taken.
    bool handleWheelEvent(const WebCore::IntPoint& position, float deltaX, float deltaY, int phase, double ageMs);
    // Whether the element at position, or one around it, takes the finger as the mouse: it has
    // touch-action: none or a data-gamepad-raw attribute.
    bool wantsRawPointer(const WebCore::IntPoint& position);
    
    
    
    void onContextMenuItemSelected(unsigned action, const char *title);
    
    void didStartPageTransition();
    void didCompletePageTransition();
    void didCommitLoad(WebFrame& frame);
    void didFinishDocumentLoad(WebFrame& frame);
    // A main-frame navigation starts, has loaded or fails: _fDidStartLoading, then
    // _fDidStopLoading once, after _fDidFailWithError when it fails.
    void didStartLoad(WebFrame& frame);
    void didFinishLoad(WebFrame& frame);
    void didFailLoad(const WebCore::ResourceError& error);
    
    Ref<WebCore::DocumentLoader> createDocumentLoader(WebCore::Frame&, WebCore::ResourceRequest&&, WebCore::SubstituteData&&);
    void updateCachedDocumentLoader(WebDocumentLoader&, WebCore::Frame&);
    
    void scalePage(double scale, const WebCore::IntPoint& origin);
    double pageScaleFactor() const;
    double totalScaleFactor() const;
    double viewScaleFactor() const;
    
    float pageZoomFactor() const;
    float textZoomFactor() const;
    void setPageAndTextZoomFactors(float pageZoomFactor, float textZoomFactor);
    
    bool mainFrameIsScrollable() const { return m_mainFrameIsScrollable; }
    
    void setAlwaysShowsHorizontalScroller(bool);
    void setAlwaysShowsVerticalScroller(bool);
    
    bool alwaysShowsHorizontalScroller() const { return m_alwaysShowsHorizontalScroller; };
    bool alwaysShowsVerticalScroller() const { return m_alwaysShowsVerticalScroller; };
    
    bool handleEditingKeyboardEvent(WebCore::KeyboardEvent& event);
    
    const std::optional<WebCore::Color>& backgroundColor() const { return m_backgroundColor; }
    
    void setInterpolationQuality(WebCore::InterpolationQuality quality) { m_interpolation = quality; }
    WebCore::InterpolationQuality interpolationQuality() const { return m_interpolation; }
    
    void setInterpolationQualityForImageViews(WebCore::InterpolationQuality quality) { m_imageInterpolation = quality; }
    WebCore::InterpolationQuality interpolationQualityForImageViews() const { return m_imageInterpolation; }
    
    void setRequiresUserGestureForMediaPlayback(bool requiresGesture);
    bool requiresUserGestureForMediaPlayback();
    
    void setInvisiblePlaybackNotAllowed(bool invisible);
    bool invisiblePlaybackNotAllowed();
    
    WebCore::IntSize size() const;
    WebCore::IntRect bounds() const { return WebCore::IntRect(WebCore::IntPoint(), size()); }
    
    WebFrame& topLevelFrame() const { return m_mainFrame; }
    
    WebCore::LocalFrame* mainFrame() const; // May return nullptr.
    WebCore::FrameView* mainFrameView() const; // May return nullptr.
    
    WTF::RefPtr<WebKit::BackForwardList> backForwardClient();
    
    void goActive();
    void goInactive();
    void goVisible();
    bool isVisible() const { return m_isVisible; }
    void goHidden();
    
    
    bool localStorageEnabled();
    void setLocalStorageEnabled(bool enabled);
    
    bool developerToolsEnabled();
    void setDeveloperToolsEnabled(bool enabled);
    
    void startLiveResize();
    void endLiveResize();
    
    void setFocusedElement(WebCore::Element *);
    WebCore::IntRect getElementBounds(WebCore::Element *);
    void setFullscreenElement(WebCore::Element *, CompletionHandler<void(WebCore::ExceptionOr<void>)>&& willEnterFullscreen, CompletionHandler<bool(bool)>&& didEnterFullscreen);
    void clearFullscreenElement();
    void didEnterFullscreen(bool isFS);
    bool isFullscreen() const;
    void exitFullscreen();
    
    void startedEditingElement(Ref<WebCore::HTMLInputElement> input);
    bool hasAutofillElements();
    void clearAutofillElements();
    void setAutofillElements(const WTF::String &login, const WTF::String &password);
    bool getAutofillElements(WTF::String &outlogin, WTF::String &outPassword);
    // The security origin of the login form's document, empty when there's no login form.
    WTF::String autofillOrigin();
    // Whether the form's user name or password field has focus.
    bool autofillFieldFocused();
    
    void setCursor(int);
    
    void invalidate();
    // Whether the next paint() or composite() has anything to show: WebCore or the app marked the view
    // since the last one, a load is going, or the compositor has a draw or an animation to run.
    bool wantsFrame() const;
    
    bool search(const WTF::String &string, WebCore::FindOptions &options, bool& outWrapped);
    
    void loadUserStyleSheet(const WTF::String &path);
    
    bool allowsScrolling();
    void setAllowsScrolling(bool allows);
    
    bool editable();
    void setEditable(bool editable);
    
    WTF::String primaryLanguage();
    WTF::String additionalLanguage();
    void setSpellingLanguages(const WTF::String &language, const WTF::String &additional);
    
    enum class ContextMenuHandling // keep in sync with WkSettings!!
    {
        Default,
        Override,
        OverrideWithShift,
        OverrideWithAlt,
        OverrideWithControl,
    };
    
    void setContextMenuHandling(ContextMenuHandling handling) { m_cmHandling = handling; }
    ContextMenuHandling contextMenuHandling() const { return m_cmHandling; }
    
    // WkHitTest support...
    WebCore::LocalFrame *fromHitTest(WebCore::HitTestResult &hitTest) const;
    bool hitTestImageToClipboard(WebCore::HitTestResult &hitTest) const;
    bool hitTestSaveImageToFile(WebCore::HitTestResult &hitTest, const WTF::String &path) const;
    void hitTestReplaceSelectedTextWidth(WebCore::HitTestResult &hitTest, const WTF::String &text) const;
    void hitTestCopySelectedText(WebCore::HitTestResult &hitTest) const;
    void hitTestCutSelectedText(WebCore::HitTestResult &hitTest) const;
    void hitTestPaste(WebCore::HitTestResult &hitTest) const;
    void hitTestSelectAll(WebCore::HitTestResult &hitTest) const;
    
    enum class ContextMenuImageFloat
    {
        None,
        Left,
        Right
    };
    
    void hitTestSetImageFloat(WebCore::HitTestResult &hitTest, ContextMenuImageFloat imageFloat);
    ContextMenuImageFloat hitTestImageFloat(WebCore::HitTestResult &hitTest) const;
    
    void flushCompositing();
    void scheduleRenderingUpdate();
    
    WTF::String misspelledWord(WebCore::HitTestResult &hitTest);
    WTF::Vector<WTF::String> misspelledWordSuggestions(WebCore::HitTestResult &hitTest);
    void markWord(WebCore::HitTestResult &hitTest);
    void learnMisspelled(WebCore::HitTestResult &hitTest);
    void ignoreMisspelled(WebCore::HitTestResult &hitTest);
    void replaceMisspelled(WebCore::HitTestResult &hitTest, const WTF::String &replacement);
    bool canUndo();
    bool canRedo();
    void undo();
    void redo();
    
    bool isDragging(void) const { return m_dragging; };
    
    
    void setRootGraphicsLayer(WebCore::GraphicsLayer*);
    
    
    void localStorageCreated(WebCore::Storage* storage);
    
    void setScreenSize(int width, int height) { m_screenWidth = width; m_screenHeight = height; };
    int screenWidth() const { return m_screenWidth; }
    int screenHeight() const { return m_screenHeight; }

    // The main frame's resource loads since its document started, for a slow load's log lines.
    Biscotti::LoadWatch& loadWatch() { return m_loadWatch; }
    
protected:
    WebPage(WebCore::PageIdentifier, WebPageCreationParameters&&);
    
    enum class WebPageScrollByMode
    {
        Pixels,
        Units,
        Pages
    };
    
    // WebChrome methods
    void repaint(const WebCore::IntRect&);
    void invalidated(bool force);
    void internalScroll(int scrollX, int scrollY, const WebCore::IntRect& area);
    void invalidateRootView(const WebCore::IntRect&);
    void scrollBy(int xDelta, int yDelta, WebPageScrollByMode mode, WebCore::Frame *inFrame = nullptr);
    void wheelScrollOrZoomBy(const int xDelta, const int yDelta, bool zoom, WebCore::Frame *inFrame = nullptr);
    void frameSizeChanged(WebCore::Frame& frame, int width, int height);
    
    void closeWindow();
    
    bool transparent() const { return m_transparent; }
    bool usesLayeredWindow() const { return m_usesLayeredWindow; }
    
    
    
private:
    Biscotti::LoadWatch m_loadWatch;
    void stoppedLoading();

    Ref<WebFrame> m_mainFrame;
    RefPtr<WebCore::Page> m_page;
    RefPtr<WebPageGroup> m_webPageGroup;
    WebViewDrawContext  *m_drawContext { nullptr };
    void *m_paintPixels { nullptr };
    int m_paintStride { 0 };
    bool m_textFieldFocused { false };
    WebCore::PageIdentifier m_pageID;
    WebCore::AutofillElements *m_autofillElements { nullptr };
    WebCore::InterpolationQuality m_interpolation = WebCore::InterpolationQuality::Default;
    WebCore::InterpolationQuality m_imageInterpolation = WebCore::InterpolationQuality::Default;
    WebCore::GraphicsLayer *m_graphicsLayer { nullptr };
    uint64_t m_pendingNavigationID { 0 };
    uint32_t m_lastQualifier { 0 };
    int  m_clickCount { 0 };
    int  m_cursor { 0 };
    int  m_cursorLock { 0 };
    int  m_middleClick[2];
    int  m_mouseLastX, m_mouseLastY;
    int  m_screenWidth { 0 };
    int  m_screenHeight { 0 };
    bool m_transparent { false };
    bool m_usesLayeredWindow { false };
    bool m_alwaysShowsHorizontalScroller { false };
    bool m_alwaysShowsVerticalScroller { false };
    bool m_mainFrameIsScrollable { true };
    bool m_trackMouse { false };
    bool m_trackMiddle { false };
    bool m_trackMiddleDidScroll { false };
    bool m_ignoreScroll { false };
    // A main-frame navigation has started and not ended, and how many have started.
    bool m_loading { false };
    unsigned m_loadsStarted { 0 };
    bool m_adBlocking { true };
    unsigned m_blockedRequests { 0 };
    bool m_justWentActive { false };
    bool m_isActive { false };
    bool m_isVisible { false };
    bool m_needsCompositingFlush { false };
    // Compositing's side: whether it's on, whether something asked for a frame since the last one
    // or an animation was running then, and the two textures it draws into in turn, each with the
    // GPU timestamp the screen reads it until, and which of them the screen showed last. One depth
    // and stencil buffer serves both.
    bool m_compositing { false };
    bool m_compositeWanted { true };
    bool m_compositeAnimating { false };
    // Set by every invalidate and rendering update request, cleared when paint() or composite() starts.
    bool m_frameWanted { true };
    std::unique_ptr<WebCore::TextureMapper> m_textureMapper;
    struct CompositeTarget {
        unsigned texture { 0 };
        unsigned framebuffer { 0 };
        uint64_t shownUntil { 0 };
    };
    CompositeTarget m_compositeTargets[2];
    unsigned m_compositeDepthStencil { 0 };
    int m_compositeWidth { 0 };
    int m_compositeHeight { 0 };
    int m_lastComposite { -1 };
    int m_shownComposite { -1 };
    std::optional<WebCore::IntRect> m_compositedVideoBox;
    CompositeCosts m_lastCompositeCosts;
    void makeCompositeTargets(int width, int height);
    void freeCompositeTargets();
    static void countLayers(const WebCore::GraphicsLayer&, CompositeCosts&);
    bool m_transitioning { false };
    bool m_cursorOverLink { false };
    bool m_darkMode { false };
    bool m_dragging { false };
    bool m_dragInside { false };
    bool m_externalNetworkRequestsEnabled { true };
    bool m_isEnteringFullscreen { false };
    RefPtr<WebCore::Element> m_focusedElement;
    RefPtr<WebCore::Element> m_fullscreenElement;
    ContextMenuHandling m_cmHandling { ContextMenuHandling::Default };
    std::optional<WebCore::Color> m_backgroundColor { WebCore::Color::white };
    WTF::URL m_hoveredURL;
    WebCore::SelectionData m_dragData;
    WebCore::DragImage m_dragImage;
    WebCore::IntSize m_dragSize;
#if ENABLE(FULLSCREEN_API)
    CompletionHandler<bool(bool)> m_didEnterFullscreen;
#endif
};

}
