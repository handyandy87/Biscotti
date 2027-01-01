#include "WebKit.h"

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <WebCore/GLESWiiU.h>
#include <WebCore/GraphicsLayerTextureMapper.h>
#include <WebCore/PaintWorkersWiiU.h>
#include <WebCore/TextureMapper.h>
#include <WebCore/TextureMapperLayer.h>
#include <WebCore/VideoHoleWiiU.h>
#include <JavaScriptCore/RegExpProfile.h>
#include <coreinit/debug.h>
#include <coreinit/filesystem_fsa.h>
#include <wiiucompat.h>
#include <gx2/event.h>
#include <sys/statvfs.h>

#include <WebCore/ApplicationCacheStorage.h>
#include <WebCore/BackForwardController.h>
#include <WebCore/CacheStorageProvider.h>
#include <WebCore/Chrome.h>
#include <WebCore/CookieJar.h>
#include <WebCore/DatabaseManager.h>
#include <WebCore/DeprecatedGlobalSettings.h>
#include <WebCore/Document.h>
#include <WebCore/DocumentLoader.h>
#include <WebCore/DocumentFullscreen.h>
#include <WebCore/DragController.h>
#include <WebCore/DragData.h>
#include <WebCore/DragItem.h>
#include <WebCore/Editing.h>
#include <WebCore/Editor.h>
#include <WebCore/Event.h>
#include <WebCore/EventHandler.h>
#include <WebCore/FocusController.h>
#include <WebCore/FontAttributes.h>
#include <WebCore/FontCache.h>
#include <WebCore/Frame.h>
#include <WebCore/FrameLoader.h>
#include <WebCore/RemoteFrameClient.h>
#include <WebCore/FrameSelection.h>
#include <WebCore/FrameTree.h>
#include <WebCore/FrameView.h>
#include <WebCore/GCController.h>
#include <WebCore/GeolocationController.h>
#include <WebCore/GeolocationError.h>
#include <WebCore/HTMLNames.h>
#include <WebCore/HTMLOListElement.h>
#include <WebCore/HTMLUListElement.h>
#include <WebCore/HTMLVideoElement.h>
#include <WebCore/HistoryController.h>
#include <WebCore/HistoryItem.h>
#include <WebCore/JSCSSStyleDeclaration.h>
#include <WebCore/JSDocument.h>
#include <WebCore/JSElement.h>
#include <WebCore/JSNodeList.h>
#include <WebCore/JSNotification.h>
#include <WebCore/WebRTCProvider.h>
#include <WebCore/LocalizedStrings.h>
#include <WebCore/LogInitialization.h>
#include <WebCore/MIMETypeRegistry.h>
#include <WebCore/MemoryCache.h>
#include <WebCore/MemoryRelease.h>
#include <WebCore/NetworkStorageSession.h>
#include <WebCore/NodeList.h>
#include <WebCore/Notification.h>
#include <WebCore/NotificationController.h>
#include <WebCore/HandleUserInputEventResult.h>
#include <WebCore/Page.h>
#include <WebCore/PrintContext.h>
//#include <WebCore/PageCache.h>
#include <WebCore/PageConfiguration.h>
#include <WebCore/PageGroup.h>
#include <WebCore/PathUtilities.h>
#include <WebCore/ProgressTracker.h>
#include <WebCore/RenderTheme.h>
#include <WebCore/RenderView.h>
#include <WebCore/RenderWidget.h>
#include <WebCore/ResourceHandle.h>
#include <WebCore/ResourceLoadObserver.h>
#include <WebCore/ResourceRequest.h>
#include <wtf/RuntimeApplicationChecks.h>
//#include <WebCore/SchemeRegistry.h>
#include <WebCore/ScriptController.h>
#include <WebCore/SecurityOrigin.h>
#include <WebCore/SecurityPolicy.h>
#include <WebCore/Settings.h>
#include <WebCore/ShouldTreatAsContinuingLoad.h>
#include <WebCore/SocketProvider.h>
#include <WebCore/StyleProperties.h>
#include <WebCore/TextResourceDecoder.h>
#include <WebCore/ThreadCheck.h>
#include <WebCore/UserAgent.h>
#include <WebCore/UserContentController.h>
#include <WebCore/UserGestureIndicator.h>
#include <WebCore/MediaStartsWiiU.h>
#include <WebCore/UserScript.h>
#include <WebCore/UserStyleSheet.h>
#include <WebCore/ValidationBubble.h>
#include <WebCore/Widget.h>
#include <WebCore/StorageNamespaceProvider.h>
#include <WebCore/FrameLoadRequest.h>
#include <WebCore/HitTestResult.h>
#include <WebCore/PlatformEvent.h>
#include <WebCore/PlatformKeyboardEvent.h>
#include <WebCore/DeprecatedGlobalSettings.h>
#include <WebCore/FrameLoaderTypes.h>
#include <WebCore/KeyboardEvent.h>
#include <WebCore/EventNames.h>
#include <WebCore/WindowsKeyboardCodes.h>
#include <WebCore/RenderLayerCompositor.h>
#include <WebCore/ContextMenuController.h>
#include <WebCore/AutofillElements.h>
#include <WebCore/DataTransfer.h>
#include <WebCore/Pasteboard.h>
#include <WebCore/PermissionController.h>
#include <WebCore/InspectorBackendClient.h>
#include <WebCore/InspectorController.h>
#include <JavaScriptCore/VM.h>
#include <WebCore/CommonVM.h>
#include <WebCore/GraphicsContextCairo.h>
#include <WebCore/WebLockRegistry.h>
#include <WebCore/FileSystemStorageConnection.h>
#include <WebCore/StorageConnection.h>
#include <WebCore/StorageEstimate.h>
#include <WebCore/StorageProvider.h>
#include <WebCore/PermissionState.h>
#include "LaunchBreakdown.h"
#include "LocalStorageQuota.h"
#include "QuotaCache.h"
#include "VolumeSpace.h"
#include "WebCompat.h"
#include "WebParity.h"
#include <WebCore/DummyModelPlayerProvider.h>
#include <WebCore/WheelEvent.h>
#include <WebCore/RenderStyleInlines.h>
#include <WebCore/NodeRenderStyle.h>
#include <WebCore/TouchAction.h>
#include <WebCore/ScrollingCoordinatorTypes.h>
#include <wtf/ASCIICType.h>
#include <wtf/HexNumber.h>
#include <WebCore/DummySpeechRecognitionProvider.h>
#include <WebCore/EmptyBadgeClient.h>
#include <WebCore/ProcessSyncClient.h>
#include "LegacySocketProvider.h"

#include <JavaScriptCore/APICast.h>
#include <JavaScriptCore/ArrayPrototype.h>
#include <JavaScriptCore/CatchScope.h>
#include <JavaScriptCore/DateInstance.h>
#include <JavaScriptCore/Exception.h>
#include <JavaScriptCore/InitializeThreading.h>
#include <JavaScriptCore/JSCJSValue.h>
#include <JavaScriptCore/JSLock.h>
#include <JavaScriptCore/JSValueRef.h>

#include <wtf/URLHelpers.h>
#include <wtf/RunLoop.h>

#include "WebPage.h"
#include "WebFrame.h"
#include "../../WebCoreSupport/PageStorageSessionProvider.h"
#include "WebCoreSupport/WebEditorClient.h"
#include "WebCoreSupport/WebChromeClient.h"
#include "WebCoreSupport/WebPluginInfoProvider.h"
#include "WebCoreSupport/WebPageGroup.h"
#include "BackForwardList.h"
#include <WebCoreSupport/WebVisitedLinkStore.h>
#include "WebCoreSupport/WebPlatformStrategies.h"
#include "WebCoreSupport/WebFrameLoaderClient.h"
#include "WebCoreSupport/WebContextMenuClient.h"
#include "WebCoreSupport/WebProgressTrackerClient.h"
#include "WebCoreSupport/LegacyHistoryItemClient.h"
#include "WebCoreSupport/WebCryptoClient.h"
#include "../../WebCoreSupport/WebBroadcastChannelRegistry.h"
#include "WebApplicationCache.h"
#include "../../Storage/WebDatabaseProvider.h"
#include "WebDocumentLoader.h"
#include "WebProcess.h"
#include <iostream>
#include <vector>
#include <functional>
#include <string.h>

#if ENABLE(MEDIA_STREAM)
#include "WebUserMediaClient.h"
#endif

#include <cairo.h>
#include "PageDamage.h"

using namespace std;
using namespace WebCore;

namespace WebCore {
extern unsigned localStorageDatabaseQuotaInBytes;
}

namespace {

	// There's no inspector to show, but WebCore's InspectorController calls its client without
	// checking, from the page's destructor among other places, so every page gets one that does
	// nothing.
	class NullInspectorBackendClient final : public WebCore::InspectorBackendClient {
		WTF_DEPRECATED_MAKE_FAST_ALLOCATED(NullInspectorBackendClient);
	public:
		void inspectedPageDestroyed() final { }
		Inspector::FrontendChannel* openLocalFrontend(WebCore::InspectorController*) final { return nullptr; }
		void bringFrontendToFront() final { }
		void highlight() final { }
		void hideHighlight() final { }
	};
}

namespace WebKit {

// Answers every Permissions API query with denied: the console has no prompt UI, and a page
// that asks for geolocation or notifications gets the same answer Notification.permission gives.
class WiiUPermissionController final : public WebCore::PermissionController {
public:
    static Ref<WiiUPermissionController> create() { return adoptRef(*new WiiUPermissionController); }

private:
    WiiUPermissionController() = default;
    void query(WebCore::ClientOrigin&&, WebCore::PermissionDescriptor, const WeakPtr<WebCore::Page>&, WebCore::PermissionQuerySource, CompletionHandler<void(std::optional<WebCore::PermissionState>)>&& callback) final
    {
        callback(WebCore::PermissionState::Denied);
    }
    void addObserver(WebCore::PermissionObserver&) final { }
    void removeObserver(WebCore::PermissionObserver&) final { }
    void permissionChanged(WebCore::PermissionName, const WebCore::SecurityOriginData&) final { }
};

// setSharedController asserts it is only set once, so this installs it on the first page.
static void ensureWiiUPermissionController()
{
    static bool installed;
    if (installed)
        return;
    installed = true;
    WebCore::PermissionController::setSharedController(WiiUPermissionController::create());
}

// Free bytes on the data folder's volume: statvfs on the folder (libwiiucompat's FSA count), then
// FSA directly when statvfs can't reach wut's client, then the same for each parent up to the
// volume root. std::filesystem::space isn't used, it answers 0 on
// the console. Runs on the SD card writer, since FSA can take seconds to count a big card.
static std::optional<uint64_t> dataVolumeFreeBytes(const std::string& directory)
{
    auto started = MonotonicTime::now();
    FSAClientHandle client = -1;
    bool tried = false;
    auto query = [&client, &tried](const std::string& path) -> std::optional<uint64_t> {
        struct statvfs info { };
        if (!statvfs(path.c_str(), &info) && info.f_bavail)
            return static_cast<uint64_t>(info.f_bavail) * (info.f_frsize ? info.f_frsize : info.f_bsize);
        if (!tried) {
            tried = true;
            FSAInit();
            client = FSAAddClient(nullptr);
        }
        // Cemu's FSAGetFreeSpaceSize writes past the 8 bytes it's handed, so the answer lands in a
        // bigger buffer.
        uint64_t answer[32] { };
        if (client >= 0 && FSAGetFreeSpaceSize(client, path.c_str(), answer) == FS_ERROR_OK)
            return answer[0];
        return std::nullopt;
    };
    auto bytes = VolumeSpace::freeBytes(directory, query);
    if (client >= 0)
        FSADelClient(client);
    OSReport("web: storage quota %llu bytes free on %s, %llu ms on the writer\n", static_cast<unsigned long long>(bytes.value_or(0)),
        directory.c_str(), static_cast<unsigned long long>((MonotonicTime::now() - started).milliseconds()));
    return bytes;
}

using QuotaHandler = CompletionHandler<void(uint64_t)>;

static QuotaCache::Cache<QuotaHandler>& quotaCache()
{
    static auto* cache = new QuotaCache::Cache<QuotaHandler>;
    return *cache;
}

static uint64_t quotaNowMs()
{
    return static_cast<uint64_t>(MonotonicTime::now().secondsSinceEpoch().milliseconds());
}

// The writer's half of a quota query. The answer goes back to the engine thread, which owns the
// cache. At exit the query is skipped and waiting pages get the last answer.
static void runQuotaQuery(void* context)
{
    std::unique_ptr<std::string> directory(static_cast<std::string*>(context));
    std::optional<uint64_t> bytes;
    if (!wiiu_writer_stopping())
        bytes = dataVolumeFreeBytes(*directory);
    callOnMainThread([bytes] {
        quotaCache().finished(quotaNowMs(), bytes);
    });
}

static void askQuota(QuotaHandler&& handler)
{
    if (!quotaCache().ask(quotaNowMs(), WTFMove(handler)))
        return;
    auto directory = WebProcess::singleton().dataDirectory().utf8();
    wiiu_writer_call_as("quota", runQuotaQuery, new std::string(directory.data(), directory.length()));
}

// navigator.storage for a page. There is no per-origin accounting, so usage is 0 and quota is the
// free space on the data folder's volume. Persistence is never granted, and the origin private
// file system isn't there.
class WiiUStorageProvider final : public WebCore::StorageProvider {
    WTF_DEPRECATED_MAKE_FAST_ALLOCATED(WiiUStorageProvider);
public:
    WiiUStorageProvider() = default;

private:
    class Connection final : public WebCore::StorageConnection {
    public:
        static Ref<Connection> create() { return adoptRef(*new Connection); }

        void getPersisted(WebCore::ClientOrigin&&, PersistCallback&& completionHandler) final { completionHandler(false); }
        void persist(const WebCore::ClientOrigin&, PersistCallback&& completionHandler) final { completionHandler(false); }
        void fileSystemGetDirectory(WebCore::ClientOrigin&&, GetDirectoryCallback&& completionHandler) final
        {
            completionHandler(WebCore::Exception { WebCore::ExceptionCode::NotSupportedError });
        }
        void getEstimate(WebCore::ClientOrigin&&, GetEstimateCallback&& completionHandler) final
        {
            askQuota(QuotaHandler { [completionHandler = WTFMove(completionHandler)](uint64_t bytes) mutable {
                WebCore::StorageEstimate estimate;
                estimate.quota = bytes;
                completionHandler(WTFMove(estimate));
            } });
        }
    };

    WebCore::StorageConnection& storageConnection() final
    {
        if (!m_connection)
            m_connection = Connection::create();
        return *m_connection;
    }
    String ensureMediaKeysStorageDirectoryForOrigin(const WebCore::SecurityOriginData&) final { return emptyString(); }
    void setMediaKeysStorageDirectory(const String&) final { }

    RefPtr<Connection> m_connection;
};

// The page as pixels: a Cairo image surface the size of the view. WebCore's invalidations mark
// 64-pixel tiles, repair() repaints only those, and the app copies the same tiles to the screen.
class WebViewDrawContext
{
public:
	WebViewDrawContext(const int width, const int height, void *pixels, const int stride)
	{
		resize(width, height, pixels, stride);
	}

	~WebViewDrawContext()
	{
		destroy();
	}

	int width() const { return m_width; }
	int height() const { return m_height; }
	cairo_surface_t *surface() const { return m_surface; }

	void invalidate(const WebCore::IntRect& rect)
	{
		// WebCore sends empty rects now and then.
		if (!rect.width() || !rect.height())
			return;
		m_damage.invalidate(rect.x(), rect.y(), rect.width(), rect.height());
	}

	void invalidate()
	{
		m_damage.invalidate();
	}

	// What's inside area moved by dx, dy. repair() moves the pixels before it paints what the move
	// uncovered.
	void scroll(int dx, int dy, const WebCore::IntRect& area)
	{
		m_scroll.scroll(m_damage, dx, dy, { area.x(), area.y(), area.width(), area.height() });
	}

	void repair(WebCore::FrameView *frameView, WebCore::InterpolationQuality interpolation)
	{
		if (!m_platformContext)
			return;
		if (WebCore::InterpolationQuality::Default != interpolation)
			m_platformContext->setImageInterpolationQuality(interpolation);
		PageDamage::Rect moved;
		if (m_scroll.pending()) {
			cairo_surface_flush(m_surface);
			moved = m_scroll.apply(cairo_image_surface_get_data(m_surface), cairo_image_surface_get_stride(m_surface));
			cairo_surface_mark_dirty(m_surface);
			m_moves++;
		}
		m_damage.visitDamagedTiles([&](const int x, const int y, const int width, const int height) {
			WebCore::IntRect rect(x, y, width, height);
			// Cairo needs the clip inside save/restore, and WebCore needs the clip at all: it paints
			// whole elements that overlap the rect but skips their children that don't.
			m_platformContext->save();
			m_platformContext->clip(WebCore::FloatRect(x, y, width, height));
			frameView->paint(*m_platformContext, rect);
			m_platformContext->restore();
			m_paintedPixels += static_cast<uint64_t>(width) * height;
		});
		cairo_surface_flush(m_surface);
		// The app copies everything that moved, painted or not.
		if (!moved.isEmpty())
			m_damage.invalidate(moved.x, moved.y, moved.width, moved.height);
	}

	void visitDamagedTiles(std::function<void(const int x, const int y, const int width, const int height)> &&visitor)
	{
		m_damage.visitDamagedTiles(WTFMove(visitor));
	}

	void clearDamage()
	{
		m_damage.clear();
	}

	// Whether the next repair() has tiles to paint or a scroll's pixels to move.
	bool hasDamage() const
	{
		return m_damage.hasDamage() || m_scroll.pending();
	}

	// The scroll moves and pixels repair() painted since the last call.
	std::pair<unsigned, uint64_t> takePaintCounts()
	{
		auto counts = std::make_pair(m_moves, m_paintedPixels);
		m_moves = 0;
		m_paintedPixels = 0;
		return counts;
	}

	// With pixels, the surface is that memory, stride bytes a row, which the embedding owns and has
	// to keep for as long as the surface lasts. Without, Cairo allocates its own.
	bool resize(const int width, const int height, void *pixels, const int stride)
	{
		if (width == m_width && height == m_height && pixels == m_pixels && m_surface)
			return false;
		destroy();
		m_scroll.reset();
		m_width = width;
		m_height = height;
		m_pixels = pixels;
		if (pixels)
			m_surface = cairo_image_surface_create_for_data(static_cast<unsigned char *>(pixels), CAIRO_FORMAT_ARGB32, width, height, stride);
		else
			m_surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
		if (cairo_surface_status(m_surface) != CAIRO_STATUS_SUCCESS) {
			cairo_surface_destroy(m_surface);
			m_surface = nullptr;
			return false;
		}
		m_cairo = cairo_create(m_surface);
		m_platformContext = new WebCore::GraphicsContextCairo(m_cairo);
		m_damage.resize(width, height);
		m_damage.invalidate();
		return true;
	}

private:
	void destroy()
	{
		delete m_platformContext;
		m_platformContext = nullptr;
		if (m_cairo)
			cairo_destroy(m_cairo);
		m_cairo = nullptr;
		if (m_surface)
			cairo_surface_destroy(m_surface);
		m_surface = nullptr;
	}

	PageDamage::TiledDamage m_damage;
	PageDamage::Scroll m_scroll;
	unsigned m_moves { 0 };
	uint64_t m_paintedPixels { 0 };
	int m_width { 0 };
	int m_height { 0 };
	void *m_pixels { nullptr };
	cairo_surface_t *m_surface { nullptr };
	cairo_t *m_cairo { nullptr };
	WebCore::GraphicsContextCairo *m_platformContext { nullptr };
};

WebCore::Page* core(WebPage *webpage)
{
	if (webpage)
    	return webpage->corePage();
	return nullptr;
}

WebCore::LocalFrame& mainframe(WebCore::Page& page)
{
	return *dynamicDowncast<WebCore::LocalFrame>(&page.mainFrame());
}

const WebCore::LocalFrame& mainframe(const WebCore::Page& page)
{
	return *dynamicDowncast<WebCore::LocalFrame>(&page.mainFrame());
}

WebPage *kit(WebCore::Page* page)
{
	return WebPage::fromCorePage(page);
}

Ref<WebPage> WebPage::create(WebCore::PageIdentifier pageID, WebPageCreationParameters&& parameters)
{
    Ref<WebPage> page = adoptRef(*new WebPage(pageID, WTFMove(parameters)));
    return page;
}

WebPage::WebPage(WebCore::PageIdentifier pageID, WebPageCreationParameters&& parameters)
	: m_mainFrame(WebFrame::create())
	, m_pageID(pageID)
{
	(void)parameters;

//	WebCore::DeprecatedGlobalSettings::setUsesOverlayScrollbars(true);
    static bool didOneTimeInitialization;
    if (!didOneTimeInitialization) {
		JSC::initialize();
		WTF::initializeMainThread();
		WebCore::NetworkStorageSession::permitProcessToUseCookieAPI(true);

#if !LOG_DISABLED || !RELEASE_LOG_DISABLED
        initializeLogChannelsIfNecessary();
#endif // !LOG_DISABLED || !RELEASE_LOG_DISABLED

        // Initialize our platform strategies first before invoking the rest
        // of the initialization code which may depend on the strategies.
        WebPlatformStrategies::initialize();

        auto& memoryPressureHandler = MemoryPressureHandler::singleton();
        memoryPressureHandler.setLowMemoryHandler([] (Critical critical, Synchronous synchronous) {
            WebCore::releaseMemory(critical, synchronous);
        });
        memoryPressureHandler.install();

        didOneTimeInitialization = true;
     }

	m_webPageGroup = WebPageGroup::getOrCreate("default"_s, makeString(WebProcess::singleton().dataDirectory(), "/WebStorage"_s));
	auto storageProvider = PageStorageSessionProvider::create();

	WebCore::PageConfiguration pageConfiguration(
        WebCore::PageIdentifier::generate(),
		WebProcess::singleton().sessionID(),
        makeUniqueRef<WebEditorClient>(this),
        LegacySocketProvider::create(),
        WebCore::WebRTCProvider::create(),
        WebCore::CacheStorageProvider::create(),
        m_webPageGroup->userContentController(),
        BackForwardList::create(this),
        WebCore::CookieJar::create(storageProvider.copyRef()),
        makeUniqueRef<WebProgressTrackerClient>(*this),
        WebCore::PageConfiguration::LocalMainFrameCreationParameters {
            CompletionHandler<UniqueRef<WebCore::LocalFrameLoaderClient>(WebCore::LocalFrame&, WebCore::FrameLoader&)> { [mainFrame = m_mainFrame](WebCore::LocalFrame& localFrame, WebCore::FrameLoader& frameLoader) {
                return makeUniqueRefWithoutRefCountedCheck<WebFrameLoaderClient>(frameLoader, mainFrame);
            } },
            WebCore::SandboxFlags { } // Set by updateSandboxFlags after instantiation.
        },
        WebCore::generateFrameIdentifier(),
        nullptr,
        makeUniqueRef<WebCore::DummySpeechRecognitionProvider>(),
        WebBroadcastChannelRegistry::getOrCreate(false),
        makeUniqueRef<WiiUStorageProvider>(),
        WebCore::DummyModelPlayerProvider::create(),
        WebCore::EmptyBadgeClient::create(),
        LegacyHistoryItemClient::singleton(),
        makeUniqueRef<WebContextMenuClient>(this),
        makeUniqueRef<WebChromeClient>(*this),
        makeUniqueRef<WebCryptoClient>(),
        makeUniqueRef<WebCore::ProcessSyncClient>()
    );

//    pageConfiguration.loaderClientForMainFrame = new WebFrameLoaderClient();
    pageConfiguration.storageNamespaceProvider = &m_webPageGroup->storageNamespaceProvider();
    pageConfiguration.visitedLinkStore = &m_webPageGroup->visitedLinkStore();
    pageConfiguration.pluginInfoProvider = &WebPluginInfoProvider::singleton();
    pageConfiguration.applicationCacheStorage = &WebApplicationCache::storage();
    pageConfiguration.databaseProvider = &WebDatabaseProvider::singleton();
    pageConfiguration.inspectorBackendClient = makeUnique<NullInspectorBackendClient>();

//dprintf("%s:%d chromeclient %p\n", __PRETTY_FUNCTION__, __LINE__, pageConfiguration.chromeClient);

	m_page = WebCore::Page::create(WTFMove(pageConfiguration));
	storageProvider->setPage(*m_page);

	WebCore::Settings& settings = m_page->settings();
    settings.setAllowDisplayOfInsecureContent(false);
    settings.setAllowRunningOfInsecureContent(false);
    // WebCore's default gives every file: page universal access. Off, only the pages
    // WebFrameLoaderClient::shouldForceUniversalAccessFromLocalURL picks (LocalAccess.h) get it.
    settings.setAllowUniversalAccessFromFileURLs(false);
    // An http image, audio or video on an https page is fetched over https instead, the way Safari
    // does, unless WEBKIT_MIXED_UPGRADE=0 or off, which blocks it. Scripts and frames stay blocked
    // either way.
    static const bool mixedUpgrade = !getenv("WEBKIT_MIXED_UPGRADE") || (strcmp(getenv("WEBKIT_MIXED_UPGRADE"), "0") && strcmp(getenv("WEBKIT_MIXED_UPGRADE"), "off"));
    settings.setUpgradeMixedContentEnabled(mixedUpgrade);
    settings.setLoadsImagesAutomatically(true);
    settings.setScriptEnabled(true);
    settings.setScriptMarkupEnabled(true);
    // WebCore leaves localStorage off, and window.localStorage is null, unless a port turns it on.
    settings.setLocalStorageEnabled(true);
    // settings.setDeferredCSSParserEnabled(true);
    settings.setDeviceWidth(860);
    settings.setDeviceHeight(344);
//    settings.setEnforceCSSMIMETypeInNoQuirksMode(true);
    settings.setShrinksStandaloneImagesToFit(true);
//    settings.setSubpixelAntialiasedLayerTextEnabled(true);
    settings.setAuthorAndUserStylesEnabled(true);
    //settings.setStandardFontFamily("DejaVu Serif");
    //settings.setSansSerifFontFamily("DejaVu Serif");
    settings.setFixedFontFamily("Courier New"_s);
    settings.setDefaultFixedFontSize(13);
	settings.setEditingBehaviorType(EditingBehaviorType::Unix);
	settings.setShouldRespectImageOrientation(true);
	settings.setTextAreasAreResizable(true);
	settings.setDataTransferItemsEnabled(true);
	settings.setDownloadAttributeEnabled(true);
    settings.setAsyncClipboardAPIEnabled(true);
#if ENABLE(OFFSCREEN_CANVAS)
    // WEBKIT_OFFSCREEN_CANVAS=0 in the environment leaves OffscreenCanvas off.
    static const bool offscreenCanvas = WebParity::enabled(getenv("WEBKIT_OFFSCREEN_CANVAS"));
    static bool offscreenCanvasLogged;
    if (!offscreenCanvasLogged) {
        offscreenCanvasLogged = true;
        OSReport("web: OffscreenCanvas %s\n", offscreenCanvas ? "on" : "off (WEBKIT_OFFSCREEN_CANVAS=0)");
    }
    settings.setOffscreenCanvasEnabled(offscreenCanvas);
#if ENABLE(OFFSCREEN_CANVAS_IN_WORKERS)
    settings.setOffscreenCanvasInWorkersEnabled(offscreenCanvas);
#endif
#endif

    // Off: the page's CacheStorageProvider is WebCore's stand-in, which rejects every call, so a page
    // that finds `caches` would only get errors from it.
    settings.setCacheAPIEnabled(false);

	settings.setForceCompositingMode(false);
	settings.setAcceleratedCompositingEnabled(false);
	settings.setAcceleratedDrawingEnabled(false);
    settings.setCanvasColorSpaceEnabled(true);
	// settings.setAccelerated2dCanvasEnabled(false);
//	settings.setAcceleratedCompositedAnimationsEnabled(false);
	settings.setAcceleratedCompositingForFixedPositionEnabled(false);

    settings.setHiddenPageDOMTimerThrottlingEnabled(true);
    settings.setHiddenPageDOMTimerThrottlingAutoIncreases(true);

#if USES_LAYERING
	settings.setAcceleratedCompositingEnabled(true);
	settings.setAcceleratedCompositingForFixedPositionEnabled(true);
#endif

	settings.setWebGLEnabled(false);

//     settings.setStorageBlockingPolicy(SecurityOrigin::StorageBlockingPolicy::BlockAllStorage);
	settings.setLocalStorageDatabasePath(makeString(WebProcess::singleton().dataDirectory(), "/LocalStorage"_s));
    // localStorage's per-origin quota is a WebCore global, 5 MiB until set. It takes effect when an
    // origin's storage is first opened. An area is read whole into the JS heap, so it stays a number.
    static const bool localStorageQuotaSet = [] {
        unsigned long megabytes = Biscotti::parseLocalStorageMegabytes(getenv("WEBKIT_LOCALSTORAGE_MB"));
        WebCore::localStorageDatabaseQuotaInBytes = static_cast<unsigned>(megabytes * 1024 * 1024);
        OSReport("web: localStorage quota %lu MiB per origin, WEBKIT_LOCALSTORAGE_MB=<MiB> (5 is WebKit's)\n", megabytes);
        return true;
    }();
    UNUSED_VARIABLE(localStorageQuotaSet);

// 	settings.setDeveloperExtrasEnabled(true);
//	settings.setXSSAuditorEnabled(true);

	settings.setVisualViewportAPIEnabled(true);

	settings.setHiddenPageCSSAnimationSuspensionEnabled(true);
	settings.setAnimatedImageAsyncDecodingEnabled(false);

    settings.setLazyIframeLoadingEnabled(true);

    settings.setDirectoryUploadEnabled(true);
    settings.setFileSystemEnabled(true);

    // new
    settings.setBeaconAPIEnabled(true);

#if ENABLE(TOUCH_EVENTS)
	// the default
	settings.setTouchEventEmulationEnabled(false);
#endif

    settings.setScreenOrientationAPIEnabled(true);

    // WEBKIT_WEB_PARITY=0 in the environment leaves out the features Safari ships and WebCore
    // keeps off by default: Permissions, Storage, CompressionStream, lazy images, userActivation.
    static const bool parity = WebParity::enabled(getenv("WEBKIT_WEB_PARITY"));
    static bool parityLogged;
    if (!parityLogged) {
        parityLogged = true;
        OSReport("web: parity switches %s\n", parity ? "on" : "off (WEBKIT_WEB_PARITY=0)");
    }
    if (parity) {
        ensureWiiUPermissionController();
        settings.setPermissionsAPIEnabled(true);
        settings.setStorageAPIEnabled(true);
        settings.setStorageAPIEstimateEnabled(true);
        settings.setCompressionStreamEnabled(true);
        settings.setLazyImageLoadingEnabled(true);
        settings.setUserActivationAPIEnabled(true);
    }

    // WEBKIT_MEDIA_CAPABILITIES=0 and WEBKIT_IDLE_CALLBACK=0 in the environment leave
    // navigator.mediaCapabilities and requestIdleCallback out of every page. The first answers from
    // the media engine's own support table, the second runs from the page's event loop.
    static const bool mediaCapabilities = WebParity::enabled(getenv("WEBKIT_MEDIA_CAPABILITIES"));
    static const bool idleCallback = WebParity::enabled(getenv("WEBKIT_IDLE_CALLBACK"));
    static bool switchesLogged;
    if (!switchesLogged) {
        switchesLogged = true;
        OSReport("web: mediaCapabilities %s, requestIdleCallback %s\n", mediaCapabilities ? "on" : "off (WEBKIT_MEDIA_CAPABILITIES=0)",
            idleCallback ? "on" : "off (WEBKIT_IDLE_CALLBACK=0)");
    }
    settings.setMediaCapabilitiesEnabled(mediaCapabilities);
    settings.setRequestIdleCallbackEnabled(idleCallback);

    // WEBKIT_COMPAT_SHIMS names the stand-ins from WebCompat.h for APIs the engine is built
    // without. None unless set. Every page shares the group, so the script goes in once.
    static bool compatAdded;
    if (!compatAdded) {
        compatAdded = true;
        const char* compat = getenv("WEBKIT_COMPAT_SHIMS");
        auto compatScript = WebCompat::script(compat);
        OSReport("web: compat shims %s\n", compatScript.empty() ? "none" : WebCompat::names(compat).c_str());
        if (!compatScript.empty())
            m_webPageGroup->userContentController().addUserScript(WebCore::mainThreadNormalWorldSingleton(), makeUnique<WebCore::UserScript>(String::fromUTF8(compatScript.c_str())));

        // WEBKIT_CACHE_SHIM=1 sets window.__biscottiCacheShimEnabled so an owned page's cache-shim.js installs
        // biscottiCaches. Native caches stays off either way.
        const char* cacheShim = getenv("WEBKIT_CACHE_SHIM");
        bool cacheShimOn = cacheShim && !strcmp(cacheShim, "1");
        OSReport("web: cache shim %s\n", cacheShimOn ? "on" : "off");
        if (cacheShimOn)
            m_webPageGroup->userContentController().addUserScript(WebCore::mainThreadNormalWorldSingleton(), makeUnique<WebCore::UserScript>(String::fromUTF8("Object.defineProperty(window,'__biscottiCacheShimEnabled',{value:true});")));
    }
//    settings.shouldIgnoreMetaViewport(true);

// crashy
//    settings.setDiagnosticLoggingEnabled(true);
//	settings.setLogsPageMessagesToSystemConsoleEnabled(true);

//  pages purged from cache on back/forward will crash + limited scope since
//  many pages can't be cached
    settings.setUsesBackForwardCache(true);
    settings.setBackForwardCacheExpirationInterval(15_min);
	
//	settings.setRequestAnimationFrameEnabled(true);

#if ENABLE(VIDEO)
       settings.setInvisibleAutoplayNotPermitted(true);
       // An app that lets its own input stand for a gesture has MediaStartsWiiU decide alone.
       settings.setRequiresUserGestureForVideoPlayback(!MediaStartsWiiU::replacesWebKitRule());
       settings.setRequiresUserGestureForAudioPlayback(!MediaStartsWiiU::replacesWebKitRule());
#endif

#if ENABLE(MEDIA_SOURCE) && ENABLE(WEB_AUDIO)
    // WEBKIT_MEDIA_SOURCE=0 and WEBKIT_WEB_AUDIO=0 in the environment leave MediaSource and
    // AudioContext out of every page.
    static const bool mediaSource = !getenv("WEBKIT_MEDIA_SOURCE") || strcmp(getenv("WEBKIT_MEDIA_SOURCE"), "0");
    static const bool webAudio = !getenv("WEBKIT_WEB_AUDIO") || strcmp(getenv("WEBKIT_WEB_AUDIO"), "0");
    static bool logged;
    if (!logged) {
        logged = true;
        OSReport("media: MSE %s, Web Audio %s\n", mediaSource ? "on" : "off (WEBKIT_MEDIA_SOURCE=0)",
            webAudio ? "on" : "off (WEBKIT_WEB_AUDIO=0)");
    }
    settings.setMediaSourceEnabled(mediaSource);
    settings.setWebAudioEnabled(webAudio);
#endif

#if ENABLE(MEDIA_STREAM)
    WebCore::provideUserMediaTo(m_page, new WebUserMediaClient(*this));
    settings.setMediaStreamEnabled(true);
    settings.setMediaDevicesEnabled(true);
#endif

#if ENABLE(NOTIFICATIONS)
    WebCore::provideNotification(m_page.get(), new WebNotificationClient(this));
#endif

	m_page->setUseColorAppearance(m_darkMode, false);

	m_mainFrame->initWithCoreMainFrame(*this, m_page->mainFrame());
    m_page->layoutIfNeeded();

    m_page->setIsVisible(true);
    m_page->setIsInWindow(true);
	m_page->setActivityState(ActivityState::WindowIsActive);

#if ENABLE(REMOTE_INSPECTOR)
    m_page->setRemoteInspectionAllowed(true);
#endif
}

WebPage::~WebPage()
{
	clearDelegateCallbacks();
	freeCompositeTargets();
	delete m_drawContext;
	delete m_autofillElements;
}

WebCore::Page *WebPage::corePage()
{
	return m_page.get();
}

const WebCore::Page *WebPage::corePage() const
{
	return m_page.get();
}

WebPage* WebPage::fromCorePage(WebCore::Page* page)
{
	if (page)
		return &static_cast<WebChromeClient&>(page->chrome().client()).page();
	return nullptr;
}

void WebPage::load(const char *url, bool ignoreCaches)
{
	static uint64_t navid = 1;

    auto* coreFrame = m_mainFrame->coreFrame();
	WTF::URL baseCoreURL = WTF::URL(WTF::URL(), String::fromUTF8(url));
	WebCore::ResourceRequest request(WTFMove(baseCoreURL));
	
	if (ignoreCaches)
		request.setCachePolicy(ResourceRequestCachePolicy::ReloadIgnoringCacheData);

    coreFrame->loader().stopForUserCancel();
	m_pendingNavigationID = navid ++;
	// The app asked for it, which lets a data: URL load in the top frame. A page's own script can't.
	FrameLoadRequest frameLoadRequest(*coreFrame, WTFMove(request));
	frameLoadRequest.setIsRequestFromClientOrUserInput();
	coreFrame->loader().load(WTFMove(frameLoadRequest));
	exitFullscreen();

//    coreFrame->loader().urlSelected(baseCoreURL, { }, nullptr, LockHistory::No, LockBackForwardList::No, MaybeSendReferrer, ShouldOpenExternalURLsPolicy::ShouldNotAllow);
}

void WebPage::loadData(const char *data, size_t length, const char *url)
{
	WTF::URL baseURL = url && *url ? WTF::URL(WTF::URL(), WTF::String::fromUTF8(url)) : WTF::aboutBlankURL();

    ResourceRequest request(WTFMove(baseURL));
    // No URL on the response and no unreachable URL, so the document is at the base URL and gets its
    // origin and cookies. about:blank on either makes the page an opaque origin.
    ResourceResponse response(URL { }, "text/html"_s, length, "UTF-8"_s);
    SubstituteData substituteData(WebCore::SharedBuffer::create(std::span(data, length)), URL { }, WTFMove(response), SubstituteData::SessionHistoryVisibility::Hidden);

	auto* coreFrame = m_mainFrame->coreFrame();
    coreFrame->loader().load(FrameLoadRequest(*coreFrame, WTFMove(request), WTFMove(substituteData)));
	exitFullscreen();
}

void WebPage::loadErrorPage(const WTF::String& html, const WTF::URL& url)
{
	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame)
		return;
	auto utf8 = html.utf8();
	ResourceResponse response(URL { url }, "text/html"_s, utf8.length(), "UTF-8"_s);
	// url as the unreachable URL is what history keeps and what a reload loads, not the error page.
	SubstituteData substituteData(WebCore::SharedBuffer::create(std::span(utf8.data(), utf8.length())), URL { url }, WTFMove(response), SubstituteData::SessionHistoryVisibility::Hidden);
	coreFrame->loader().load(FrameLoadRequest(*coreFrame, ResourceRequest(URL { url }), WTFMove(substituteData)));
}

bool WebPage::reload(const char *url)
{
	auto *mainframe = mainFrame();
	if (mainframe)
	{
		WTF::URL expectedURL = WTF::URL(WTF::URL(), WTF::String::fromUTF8(url));
		
		exitFullscreen();

		OptionSet<ReloadOption> options;
		options.add(ReloadOption::FromOrigin);

		DocumentLoader *loader = mainFrame()->loader().documentLoader();
		
		bool canReload = loader && loader->request().url() == expectedURL;
		
		if (canReload)
		{
			mainframe->loader().reload(options);
		}
		else
		{
			load(url, true);
		}

		return true;
	}
	
	return false;
}

void WebPage::stop()
{
	auto *mainframe = mainFrame();
	if (mainframe)
		mainframe->loader().stopForUserCancel();
	exitFullscreen();
}

WebCore::CertificateInfo WebPage::getCertificate(void)
{
	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame)
		return { };

    DocumentLoader* documentLoader = coreFrame->loader().documentLoader();
    if (!documentLoader)
        return { };

    return valueOrCompute(documentLoader->response().certificateInfo(), [] { return CertificateInfo(); });
}

void WebPage::run(const char *js)
{
	WTF::RefPtr<WebPage> protect(this);

	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame)
		return;

	coreFrame->script().executeScriptIgnoringException(String::fromUTF8(js), JSC::SourceTaintedOrigin::Untainted);
}

void *WebPage::evaluate(const char *js, WTF::Function<void *(const char *)>&& cb)
{
	WTF::RefPtr<WebPage> protect(this);

	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame)
		return nullptr;

	auto result = coreFrame->script().executeScriptIgnoringException(String::fromUTF8(js), JSC::SourceTaintedOrigin::Untainted);
	if (!m_mainFrame->coreFrame() || !result || (!result.isBoolean() && !result.isString() && !result.isNumber()))
	{
		return cb("");
	}

    JSC::JSGlobalObject* lexicalGlobalObject = coreFrame->script().globalObject(WebCore::mainThreadNormalWorldSingleton());
    JSC::JSLockHolder lock(lexicalGlobalObject);
	auto ustring = result.toWTFString(lexicalGlobalObject).utf8();
	return cb(ustring.data());
}

void *WebPage::getInnerHTML(WTF::Function<void *(const char *)>&& cb)
{
    auto* coreFrame = m_mainFrame->coreFrame();
	if (coreFrame)
	{
		WTF::String inner = coreFrame->document()->documentElement()->innerHTML();
		auto uinner = inner.utf8();
		return cb(uinner.data());
	}
	
	return nullptr;
}

void WebPage::setInnerHTML(const char *html)
{
    auto* coreFrame = m_mainFrame->coreFrame();
	if (coreFrame)
	{
		coreFrame->document()->documentElement()->setInnerHTML(WTF::String::fromUTF8(html));
	}
}

bool WebPage::goBack()
{
	return m_page->backForward().goBack();
}

bool WebPage::goForward()
{
	return m_page->backForward().goForward();
}

bool WebPage::canGoBack()
{
	return m_page->backForward().canGoBackOrForward(-1);
}

bool WebPage::canGoForward()
{
	return m_page->backForward().canGoBackOrForward(1);
}

void WebPage::goToItem(WebCore::HistoryItem& item)
{
    auto* localFrame = mainFrame();
    if (localFrame)
        m_page->goToItem(*localFrame, item, FrameLoadType::IndexedBackForward, ShouldTreatAsContinuingLoad::No);
}

WTF::RefPtr<WebKit::BackForwardList> WebPage::backForwardClient()
{
	Ref<BackForwardList> client(static_cast<BackForwardList&>(m_page->backForward().client()));
	return client;
}

void WebPage::willBeDisposed()
{
	auto *mainframe = mainFrame();
	exitFullscreen();

	clearDelegateCallbacks();
	
//	stop();
	if (mainframe)
		mainframe->loader().detachFromParent();
		
    m_page = nullptr;
    // The layers went with the page, and the GL layer may be stopped once the View is gone.
    freeCompositeTargets();

//    WebKit::DeferredPageDestructor::createDeferredPageDestructor(std::unique_ptr<WebCore::Page>(page));
		
}

LocalFrame* WebPage::mainFrame() const
{
    return m_page ? dynamicDowncast<WebCore::LocalFrame>(&m_page->mainFrame()) : nullptr;
}

FrameView* WebPage::mainFrameView() const
{
    if (auto* frame = mainFrame())
        return frame->view();
	
    return nullptr;
}

PAL::SessionID WebPage::sessionID() const
{
	return m_page->sessionID();
}

bool WebPage::javaScriptEnabled() const
{
	return m_page->settings().isScriptEnabled();
}

void WebPage::setJavaScriptEnabled(bool enabled)
{
	return m_page->settings().setScriptEnabled(enabled);
}

bool WebPage::adBlockingEnabled() const
{
	return m_adBlocking;
}

void WebPage::setAdBlockingEnabled(bool enabled)
{
	m_adBlocking = enabled;
}

bool WebPage::touchEventsEnabled() const
{
#if ENABLE(TOUCH_EVENTS)
	return m_page->settings().isTouchEventEmulationEnabled();
#else
	return false;
#endif
}

void WebPage::setTouchEventsEnabled(bool enabled)
{
#if ENABLE(TOUCH_EVENTS)
	m_page->settings().setTouchEventEmulationEnabled(enabled);
#else
	UNUSED_PARAM(enabled);
#endif
}

bool WebPage::thirdPartyCookiesAllowed() const
{
	return m_page->settings().isThirdPartyCookieBlockingDisabled();
}

void WebPage::setThirdPartyCookiesAllowed(bool blocked)
{
	m_page->settings().setIsThirdPartyCookieBlockingDisabled(blocked);
}

bool WebPage::darkModeEnabled() const
{
	return m_darkMode;
}

void WebPage::setDarkModeEnabled(bool enabled)
{
	if (enabled != m_darkMode)
	{
		m_darkMode = enabled;
		m_page->setUseColorAppearance(m_darkMode, false);
	}
}

void WebPage::setRequiresUserGestureForMediaPlayback(bool requiresGesture)
{
#if ENABLE(VIDEO)
	m_page->settings().setRequiresUserGestureForAudioPlayback(requiresGesture);
	m_page->settings().setRequiresUserGestureForVideoPlayback(requiresGesture);
#else
	(void)requiresGesture;
#endif
}

bool WebPage::requiresUserGestureForMediaPlayback()
{
#if ENABLE(VIDEO)
	return m_page->settings().requiresUserGestureForAudioPlayback();
#else
	return true;
#endif
}

void WebPage::setInvisiblePlaybackNotAllowed(bool invisible)
{
#if ENABLE(VIDEO)
	m_page->settings().setInvisibleAutoplayNotPermitted(invisible);
#else
	(void)invisible;
#endif
}

bool WebPage::invisiblePlaybackNotAllowed()
{
#if ENABLE(VIDEO)
	return m_page->settings().invisibleAutoplayNotPermitted();
#else
	return true;
#endif
}

void WebPage::goActive()
{
    corePage()->focusController().setActive(true);
    corePage()->focusController().setFocused(true);
    m_justWentActive = true;
    m_isActive = true;

    // make sure things really update after state change, like text caret blinking
    m_page->updateRendering();
    m_page->finalizeRenderingUpdate({ });
}

void WebPage::goInactive()
{
	m_justWentActive = false;
	m_isActive = false;
    corePage()->focusController().setFocused(false);
}

void WebPage::goVisible()
{
    m_isVisible = true;
    corePage()->setIsVisible(true);
    corePage()->focusController().setActive(true);
    
    m_page->updateRendering();
    m_page->finalizeRenderingUpdate({ });
}

void WebPage::goHidden()
{
	m_isVisible = false;
	corePage()->setIsVisible(false);
    corePage()->focusController().setActive(false);
}

bool WebPage::localStorageEnabled()
{
	WebCore::Settings& settings = m_page->settings();
	return settings.localStorageEnabled();
}

void WebPage::setLocalStorageEnabled(bool enabled)
{
	WebCore::Settings& settings = m_page->settings();
	settings.setLocalStorageEnabled(enabled);
}

bool WebPage::developerToolsEnabled()
{
	WebCore::Settings& settings = m_page->settings();
	return settings.developerExtrasEnabled();
}

void WebPage::setDeveloperToolsEnabled(bool enabled)
{
	WebCore::Settings& settings = m_page->settings();
	settings.setDeveloperExtrasEnabled(enabled);
}

void WebPage::startLiveResize()
{
	auto* coreFrame = m_mainFrame->coreFrame();
	coreFrame->view()->willStartLiveResize();
}

void WebPage::endLiveResize()
{
	auto* coreFrame = m_mainFrame->coreFrame();
	coreFrame->view()->willEndLiveResize();
	corePage()->setIsVisible(true);
    corePage()->focusController().setActive(true);
}

void WebPage::setFocusedElement(WebCore::Element *element)
{
	// this is called by the Chrome
	if (element)
		m_focusedElement = Ref{*element};
	else
		m_focusedElement = nullptr;

	// Focus arriving at a text field, or leaving one, goes to the embedding, for its keyboard.
	bool textField = element && element->isTextField() && !element->isDisabledFormControl();
	if (textField || m_textFieldFocused) {
		m_textFieldFocused = textField;
		if (_fTextFieldFocusChanged)
			_fTextFieldFocusChanged(textField ? element : nullptr);
	}
}

void WebPage::setFullscreenElement(WebCore::Element *element, CompletionHandler<void(WebCore::ExceptionOr<void>)>&& willEnterFullscreen, CompletionHandler<bool(bool)>&& didEnterFullscreen)
{
#if ENABLE(FULLSCREEN_API)
    if (m_fullscreenElement)
    {
        willEnterFullscreen({ });
        didEnterFullscreen(false);
        return;
    }

    if (!element)
        return; // not supposed to happen!

    m_fullscreenElement = Ref{*element};
    if (m_fullscreenElement)
	{
        willEnterFullscreen(m_fullscreenElement->document().fullscreen().willEnterFullscreen(*m_fullscreenElement, WebCore::HTMLMediaElementEnums::VideoFullscreenModeStandard));

        if (_fZoomChangedByWheel)
            _fZoomChangedByWheel();
            
        if (_fEnterFullscreen)
        {
            m_didEnterFullscreen = WTFMove(didEnterFullscreen);

            _fEnterFullscreen();

            if (m_drawContext)
                m_drawContext->invalidate();
        }
        else
        {
            didEnterFullscreen(false);
        }
    }
#endif
}

void WebPage::didEnterFullscreen(bool isFS)
{
#if ENABLE(FULLSCREEN_API)
    if (m_didEnterFullscreen)
    {
        m_didEnterFullscreen(isFS);
        m_didEnterFullscreen = nullptr;
    }
#endif
}

void WebPage::clearFullscreenElement()
{
#if ENABLE(FULLSCREEN_API)
    if (m_fullscreenElement)
    {
        if (m_didEnterFullscreen)
        {
            return;
        }

        if (_fZoomChangedByWheel)
            _fZoomChangedByWheel();
            
        if (_fExitFullscreen)
        {
            _fExitFullscreen();

            if (m_drawContext)
                m_drawContext->invalidate();
        }
    }
    
    m_fullscreenElement = nullptr;
#endif
}

bool WebPage::isFullscreen() const
{
	return nullptr != m_fullscreenElement;
}

void WebPage::exitFullscreen()
{
#if ENABLE(FULLSCREEN_API)
    auto* coreFrame = m_mainFrame->coreFrame();
    if (!coreFrame || !m_drawContext)
        return;
    
    auto* frameView = coreFrame->view();
    if (!frameView)
        return;
    
    frameView->frame().document()->fullscreen().fullyExitFullscreen();
#endif
}

WebCore::IntRect WebPage::getElementBounds(WebCore::Element *e)
{
	if (e && e->isConnected())
		return e->boundsInRootViewSpace();
	return { };
}

void WebPage::startedEditingElement(Ref<WebCore::HTMLInputElement> input)
{
	if (nullptr == m_autofillElements)
		m_autofillElements = new WebCore::AutofillElements();
	if (m_autofillElements)
	{
		if (m_autofillElements->computeAutofillElements(input))
		{
			if (_fHasAutofill)
				_fHasAutofill();
		}
		else
		{
			delete m_autofillElements;
			m_autofillElements = nullptr;
		}
	}
}

bool WebPage::hasAutofillElements()
{
	if (m_autofillElements)
		return true;
	return false;
}

void WebPage::clearAutofillElements()
{
	if (m_autofillElements)
		delete m_autofillElements;
	m_autofillElements = nullptr;
}

void WebPage::setAutofillElements(const WTF::String &login, const WTF::String &password)
{
	if (!m_autofillElements)
		return;
	// Held here: the page's input handler for the first field can clear m_autofillElements.
	RefPtr usernameField = const_cast<WebCore::HTMLInputElement*>(m_autofillElements->username());
	RefPtr passwordField = const_cast<WebCore::HTMLInputElement*>(m_autofillElements->password());
	// The field before the password in tab order can be in another site's frame.
	if (usernameField && passwordField && &usernameField->document() != &passwordField->document())
		usernameField = nullptr;
	if (usernameField)
		usernameField->setValueForUser(login);
	if (passwordField)
		passwordField->setValueForUser(password);
}

WTF::String WebPage::autofillOrigin()
{
	if (!m_autofillElements)
		return { };
	const WebCore::HTMLInputElement* field = m_autofillElements->password() ? m_autofillElements->password() : m_autofillElements->username();
	if (!field)
		return { };
	return field->document().securityOrigin().toString();
}

bool WebPage::autofillFieldFocused()
{
	if (!m_autofillElements)
	{
		// Any frame's navigation clears them, and a field that kept focus isn't reported again.
		auto* frame = m_page ? m_page->focusController().focusedOrMainFrame() : nullptr;
		RefPtr document = frame ? frame->document() : nullptr;
		RefPtr input = document ? dynamicDowncast<WebCore::HTMLInputElement>(document->focusedElement()) : nullptr;
		if (!input)
			return false;
		auto elements = std::make_unique<WebCore::AutofillElements>();
		if (!elements->computeAutofillElements(*input))
			return false;
		m_autofillElements = elements.release();
	}
	const WebCore::HTMLInputElement* username = m_autofillElements->username();
	const WebCore::HTMLInputElement* password = m_autofillElements->password();
	return (username && username->focused()) || (password && password->focused());
}

bool WebPage::getAutofillElements(WTF::String &outlogin, WTF::String &outPassword)
{
	if (m_autofillElements)
	{
		if (m_autofillElements->username())
		{
			outlogin = m_autofillElements->username()->value();
		}
		
		if (m_autofillElements->password())
		{
			outPassword = m_autofillElements->password()->value();
		}
		
		return true;
	}

	return false;
}

void WebPage::setCursor(int cursor)
{
	if (m_cursor != cursor)
	{
		m_cursor = cursor;

		if (_fSetCursor)
			_fSetCursor(cursor);
	}
}

void WebPage::didStartPageTransition()
{
	m_transitioning = true;
}

void WebPage::didCompletePageTransition()
{
}

void WebPage::didCommitLoad(WebFrame& frame)
{
//    resetFocusedElementForFrame(frame);

    if (!frame.isMainFrame())
    {
        return;
    }

    m_transitioning = false;
    m_blockedRequests = 0;

    // Only restore the scale factor for standard frame loads (of the main frame).
    if (frame.coreFrame()->loader().loadType() == WebCore::FrameLoadType::Standard) {
        Page* page = frame.coreFrame()->page();

        if (page && page->pageScaleFactor() != 1)
            scalePage(1, IntPoint());
    }

}

void WebPage::didFinishDocumentLoad(WebFrame& frame)
{
    if (!frame.isMainFrame())
    {
        return;
	}

	corePage()->resumeActiveDOMObjectsAndAnimations();

}

void WebPage::didStartLoad(WebFrame& frame)
{
    if (!frame.isMainFrame())
        return;

    m_loading = true;
    ++m_loadsStarted;
    if (_fDidStartLoading)
        _fDidStartLoading();
}

void WebPage::didFinishLoad(WebFrame& frame)
{
    if (!frame.isMainFrame())
        return;

    if (JSC::RegExpProfile::enabled())
        JSC::RegExpProfile::printTotal();
    Biscotti::launchFirstPageLoaded();
    stoppedLoading();
}

void WebPage::didFailLoad(const WebCore::ResourceError& error)
{
    auto loadsStarted = m_loadsStarted;
    if (_fDidFailWithError)
        _fDidFailWithError(error);
    // A load the embedding starts from _fDidFailWithError gets its own start and stop.
    if (m_loadsStarted == loadsStarted)
        stoppedLoading();
}

void WebPage::stoppedLoading()
{
    // A page that already loaded can still fail, when a fetch it made later gets stopped.
    if (!m_loading)
        return;

    m_loading = false;
    if (_fDidStopLoading)
        _fDidStopLoading();
}

Ref<DocumentLoader> WebPage::createDocumentLoader(Frame& frame, ResourceRequest&& request, SubstituteData&& substituteData)
{
    Ref<WebDocumentLoader> documentLoader = WebDocumentLoader::create(WTFMove(request), WTFMove(substituteData));

    if (frame.isMainFrame()) {
        if (m_pendingNavigationID) {
            documentLoader->setNavigationID(m_pendingNavigationID);
            m_pendingNavigationID = 0;
        }

    }

    return documentLoader;
}

void WebPage::updateCachedDocumentLoader(WebDocumentLoader& documentLoader, Frame& frame)
{
    if (m_pendingNavigationID && frame.isMainFrame()) {
        documentLoader.setNavigationID(m_pendingNavigationID);
        m_pendingNavigationID = 0;
    }
}

WebCore::IntSize WebPage::size() const
{
	if (m_drawContext)
		return WebCore::IntSize(m_drawContext->width(), m_drawContext->height());
	return WebCore::IntSize();
}

double WebPage::totalScaleFactor() const
{
    return m_page->pageScaleFactor();
}

double WebPage::pageScaleFactor() const
{
    return totalScaleFactor() / viewScaleFactor();
}

double WebPage::viewScaleFactor() const
{
    return m_page->viewScaleFactor();
}

float WebPage::pageZoomFactor() const
{
	auto* coreFrame = m_mainFrame->coreFrame();
	return coreFrame->pageZoomFactor();
}

float WebPage::textZoomFactor() const
{
	auto* coreFrame = m_mainFrame->coreFrame();
	return coreFrame->textZoomFactor();
}

void WebPage::setPageAndTextZoomFactors(float pageZoomFactor, float textZoomFactor)
{
	auto* coreFrame = m_mainFrame->coreFrame();
	coreFrame->setPageAndTextZoomFactors(pageZoomFactor, textZoomFactor);
}

void WebPage::scalePage(double scale, const IntPoint& origin)
{
    double totalScale = scale * viewScaleFactor();
    bool willChangeScaleFactor = totalScale != totalScaleFactor();

    m_page->setPageScaleFactor(totalScale, origin);

    // We can't early return before setPageScaleFactor because the origin might be different.
    if (!willChangeScaleFactor)
    {
        return;
	}

	if (m_drawContext)
	{
		m_drawContext->invalidate();
	}
	
	invalidated(false);
}

void WebPage::setAlwaysShowsHorizontalScroller(bool alwaysShowsHorizontalScroller)
{
    if (alwaysShowsHorizontalScroller == m_alwaysShowsHorizontalScroller)
        return;

    m_alwaysShowsHorizontalScroller = alwaysShowsHorizontalScroller;
    auto view = mainFrame()->view();
    if (!alwaysShowsHorizontalScroller)
        view->setHorizontalScrollbarLock(false);
    view->setHorizontalScrollbarMode(alwaysShowsHorizontalScroller ? ScrollbarMode::AlwaysOn : m_mainFrameIsScrollable ? ScrollbarMode::Auto : ScrollbarMode::AlwaysOff, alwaysShowsHorizontalScroller || !m_mainFrameIsScrollable);
}

void WebPage::setAlwaysShowsVerticalScroller(bool alwaysShowsVerticalScroller)
{
    if (alwaysShowsVerticalScroller == m_alwaysShowsVerticalScroller)
        return;

    m_alwaysShowsVerticalScroller = alwaysShowsVerticalScroller;
    auto view = mainFrame()->view();
    if (!alwaysShowsVerticalScroller)
        view->setVerticalScrollbarLock(false);
    view->setVerticalScrollbarMode(alwaysShowsVerticalScroller ? ScrollbarMode::AlwaysOn : m_mainFrameIsScrollable ? ScrollbarMode::Auto : ScrollbarMode::AlwaysOff, alwaysShowsVerticalScroller || !m_mainFrameIsScrollable);
}

void WebPage::repaint(const WebCore::IntRect& rect)
{
	if (!m_drawContext)
		return;

	WebCore::IntRect realRect(0, 0, m_drawContext->width(), m_drawContext->height());
	realRect.intersect(rect);

//	if (rect.x() < 0)
//	DumpTaskState(FindTask(0));

	if (m_drawContext)
		m_drawContext->invalidate(realRect);

	invalidated(false);
}

// WEBKIT_SCROLL_BLIT=1 in the environment has a painted page's scroll move the pixels already
// there and paint only what the move uncovered and what WebCore invalidates. Set to anything, it
// logs what the painted page painted every 10 s, so 0 gives the numbers without the move.
enum class ScrollBlit { Unset, Off, On };

static ScrollBlit scrollBlitMode()
{
	static const ScrollBlit mode = [] {
		const char* value = getenv("WEBKIT_SCROLL_BLIT");
		auto mode = !value ? ScrollBlit::Unset : !strcmp(value, "1") ? ScrollBlit::On : ScrollBlit::Off;
		OSReport("web: scroll blit %s\n", mode == ScrollBlit::On ? "on" : mode == ScrollBlit::Off ? "off, paint counts logged" : "off (WEBKIT_SCROLL_BLIT=1 turns it on)");
		return mode;
	}();
	return mode;
}

static bool scrollBlitEnabled()
{
	return scrollBlitMode() == ScrollBlit::On;
}

// Adds up a painted page's paints and logs them every 10 s.
static void countPaint(std::pair<unsigned, uint64_t> counts, Seconds time)
{
	static MonotonicTime start = MonotonicTime::now();
	static unsigned paints, moves;
	static uint64_t pixels;
	static Seconds spent;
	paints++;
	moves += counts.first;
	pixels += counts.second;
	spent += time;
	auto now = MonotonicTime::now();
	if (now - start < 10_s)
		return;
	OSReport("web: painted page %u paints, %u scroll moves, %u kpx in %u ms over %u s, blit %s\n", paints, moves,
		static_cast<unsigned>(pixels / 1000), static_cast<unsigned>(spent.milliseconds()), static_cast<unsigned>((now - start).seconds()),
		scrollBlitEnabled() ? "on" : "off");
	start = now;
	paints = moves = 0;
	pixels = 0;
	spent = { };
}

void WebPage::invalidated(bool force)
{
	m_frameWanted = true;
	if (_fInvalidate)
		_fInvalidate(force);
}

bool WebPage::wantsFrame() const
{
	return m_frameWanted || m_loading || m_needsCompositingFlush || (!m_compositing && m_drawContext && m_drawContext->hasDamage()) || (m_compositing && (m_compositeWanted || m_compositeAnimating));
}

void WebPage::invalidateRootView(const WebCore::IntRect& rect)
{
	// WebCore asks for the view to be shown again around a scroll, with nothing in it painted again.
	if (scrollBlitEnabled() && !m_compositing) {
		invalidated(false);
		return;
	}
	repaint(rect);
}

void WebPage::internalScroll(int scrollX, int scrollY, const WebCore::IntRect& area)
{
	// Everything in view moved, so every tile gets painted again, or with the blit, only what the
	// move uncovered.
	if (m_drawContext) {
		if (scrollBlitEnabled() && !m_compositing)
			m_drawContext->scroll(scrollX, scrollY, area);
		else
			m_drawContext->invalidate();
	}

	if (!m_ignoreScroll)
	{
		auto* coreFrame = m_mainFrame->coreFrame();
		if (!coreFrame)
			return;
		WebCore::FrameView *view = coreFrame->view();
		if (!view)
			return;
		WebCore::ScrollPosition sp = view->scrollPosition();
		if (_fScroll)
			_fScroll(sp.x(), sp.y());
		invalidated(false);
	}
}

void WebPage::frameSizeChanged(WebCore::Frame& frame, int width, int height)
{
	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame)
		return;
	WebCore::FrameView *view = coreFrame->view();
	if (!view)
		return;

	if (coreFrame == &frame)
	{
		WebCore::ScrollPosition sp = view->scrollPosition();
		if (_fSetDocumentSize)
			_fSetDocumentSize(width, height);
		if (_fScroll)
			_fScroll(sp.x(), sp.y());
	}
}

void WebPage::closeWindow()
{
	if (_fCloseWindow)
		_fCloseWindow();
}

void WebPage::setVisibleSize(const int width, const int height)
{
	bool resized = false;
	if (nullptr == m_drawContext)
	{
		m_drawContext = new WebViewDrawContext(width, height, m_paintPixels, m_paintStride);
		resized = true;
	}
	else
	{
		resized = m_drawContext->resize(width, height, m_paintPixels, m_paintStride);
	}

	if (resized)
	{

  		auto* coreFrame = m_mainFrame->coreFrame();
		auto* frameView = coreFrame ? coreFrame->view() : nullptr;
//  		coreFrame->document()->updateStyleIfNeeded();
		if (frameView)
		{
			frameView->resize(width, height);
			frameView->availableContentSizeChanged(WebCore::ScrollableArea::AvailableSizeChangeReason::AreaSizeChanged);
			frameView->updateLayoutAndStyleIfNeededRecursive();
		}

//		corePage()->mainFrame().view()->enableAutoSizeMode(true, { width, height });
	}
}

void WebPage::setScroll(const int x, const int y)
{
	if (!m_drawContext)
		return;
	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame)
		return;
	WebCore::FrameView *view = coreFrame->view();

	m_ignoreScroll = true;
	view->setScrollPosition(WebCore::ScrollPosition(x, y));
	m_ignoreScroll = false;

	invalidated(false);
}

int WebPage::scrollLeft()
{
	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame)
		return 0;
	WebCore::FrameView *view = coreFrame->view();
	return view->scrollPosition().x();
}

int WebPage::scrollTop()
{
	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame)
		return 0;
	WebCore::FrameView *view = coreFrame->view();
	return view->scrollPosition().y();
}

void WebPage::scrollBy(int xDelta, int yDelta, WebPage::WebPageScrollByMode mode, WebCore::Frame *inFrame)
{
	auto* coreFrame = inFrame ? downcast<LocalFrame>(inFrame) : m_mainFrame->coreFrame();
	if (!coreFrame)
		return;
	WebCore::FrameView *view = coreFrame->view();
	WebCore::ScrollPosition sp = view->scrollPosition();
	WebCore::ScrollPosition spMin = view->minimumScrollPosition();
	WebCore::ScrollPosition spMax = view->maximumScrollPosition();

	if (mode == WebPageScrollByMode::Pages)
	{
		xDelta *= Scrollbar::pageStep(view->visibleWidth());
		yDelta *= Scrollbar::pageStep(view->visibleHeight());
	}
	else if (mode == WebPageScrollByMode::Units)
	{
		xDelta *= Scrollbar::pixelsPerLineStep();
		yDelta *= Scrollbar::pixelsPerLineStep();
	}

	int x = sp.x() - xDelta;
	int y = sp.y() - yDelta;

	x = std::max(x, spMin.x());
	x = std::min(x, spMax.x());
	
	y = std::max(y, spMin.y());
	y = std::min(y, spMax.y());

	view->setScrollPosition(WebCore::ScrollPosition(x, y));

	invalidated(false);
}

void WebPage::wheelScrollOrZoomBy(const int xDelta, const int yDelta, bool zoom, WebCore::Frame *inFrame)
{
	if (zoom)
	{
		float factor = pageZoomFactor();
		if (yDelta < 0)
			factor -= 0.05;
		else
			factor += 0.05;
		setPageAndTextZoomFactors(factor, textZoomFactor());
		
		if (_fZoomChangedByWheel)
			_fZoomChangedByWheel();
	}
	else
	{
		scrollBy(xDelta, yDelta, WebPageScrollByMode::Units, inFrame);
	}
}

void WebPage::paint(const std::function<void(cairo_surface_t *surface, const int x, const int y, const int width, const int height)>& copyTile)
{
	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame || !m_drawContext)
		return;

	auto* frameView = coreFrame->view();
	if (!frameView)
		return;

	m_frameWanted = false;
	if (m_needsCompositingFlush) {
		m_needsCompositingFlush = false;
		m_page->updateRendering();
		m_page->finalizeRenderingUpdate({ });
	}

	// Layout, the rendering update and its finalizing have to run in this order.
	m_page->layoutIfNeeded();
	m_page->updateRendering();
	OptionSet<FinalizeRenderingUpdateFlags> flags;
	flags.add(FinalizeRenderingUpdateFlags::ApplyScrollingTreeLayerPositions);
	m_page->finalizeRenderingUpdate(flags);

	auto interpolation = m_interpolation;
	if (frameView->frame().document()->isImageDocument())
		interpolation = m_imageInterpolation;

	OptionSet<WebCore::PaintBehavior> oldBehavior = frameView->paintBehavior();
	OptionSet<WebCore::PaintBehavior> paintBehavior = oldBehavior;
	paintBehavior.add(WebCore::PaintBehavior::FlattenCompositingLayers);
	paintBehavior.add(WebCore::PaintBehavior::Snapshotting);
	frameView->setPaintBehavior(paintBehavior);
	auto paintStart = MonotonicTime::now();
	m_drawContext->repair(frameView, interpolation);
	if (scrollBlitMode() != ScrollBlit::Unset)
		countPaint(m_drawContext->takePaintCounts(), MonotonicTime::now() - paintStart);
	frameView->setPaintBehavior(oldBehavior);

	auto* surface = m_drawContext->surface();
	m_drawContext->visitDamagedTiles([&](const int x, const int y, const int width, const int height) {
		copyTile(surface, x, y, width, height);
	});
	m_drawContext->clearDamage();
}

// O0 or crashes. wtf?
#pragma GCC push_options
#pragma GCC optimize ("O0")

#pragma GCC pop_options

void WebPage::invalidate()
{
	if (m_drawContext)
		m_drawContext->invalidate();
	invalidated(true);
}

bool WebPage::search(const WTF::String &string, WebCore::FindOptions &options, bool& outWrapped)
{
	WebCore::Page *cp = corePage();

	if (cp)
	{
		WebCore::DidWrap didWrap(WebCore::DidWrap::No);
		auto found = cp->findString(string, options, &didWrap);
		outWrapped = didWrap == WebCore::DidWrap::Yes;
		return found.has_value();
	}
	
	return false;
}

void WebPage::loadUserStyleSheet(const WTF::String &path)
{
	WebCore::Settings& settings = m_page->settings();
	settings.setUserStyleSheetLocation(path.isEmpty() ? WTF::URL() : WTF::URL(WTF::URL(), path));
}

bool WebPage::allowsScrolling()
{
	auto* coreFrame = m_mainFrame->coreFrame();
	if (coreFrame)
		return coreFrame->view()->canHaveScrollbars();
	return false;
}

void WebPage::setAllowsScrolling(bool allows)
{
	auto* coreFrame = m_mainFrame->coreFrame();
	if (coreFrame)
		coreFrame->view()->setCanHaveScrollbars(allows);
}

bool WebPage::editable()
{
	return m_page->isEditable();
}

void WebPage::setEditable(bool editable)
{
	m_page->setEditable(editable);

	if (editable)
	{
		auto* coreFrame = m_mainFrame->coreFrame();
		coreFrame->document()->securityOrigin().grantLoadLocalResources();
		WebEditorClient *client = reinterpret_cast<WebEditorClient *>(coreFrame->editor().client());
		client->onSpellcheckingLanguageChanged(); // force spellchecker pass, if enabled
	}
}

WTF::String WebPage::primaryLanguage()
{
	auto* coreFrame = m_mainFrame->coreFrame();
	WebEditorClient *client = reinterpret_cast<WebEditorClient *>(coreFrame->editor().client());
	return client->primarySpellCheckingLanguage();
}

WTF::String WebPage::additionalLanguage()
{
	auto* coreFrame = m_mainFrame->coreFrame();
	WebEditorClient *client = reinterpret_cast<WebEditorClient *>(coreFrame->editor().client());
	return client->additionalSpellCheckingLanguage();
}

void WebPage::setSpellingLanguages(const WTF::String &language, const WTF::String &additional)
{
	auto* coreFrame = m_mainFrame->coreFrame();
	WebEditorClient *client = reinterpret_cast<WebEditorClient *>(coreFrame->editor().client());
	if (client)
		client->setSpellCheckingLanguages(language, additional);
}

void WebPage::flushCompositing()
{
	m_needsCompositingFlush = true;
	m_compositeWanted = true;

	invalidated(false);

}

void WebPage::scheduleRenderingUpdate()
{
	m_compositeWanted = true;
	invalidated(false);
}

static const unsigned ControlKey = 1 << 0;
static const unsigned AltKey = 1 << 1;
static const unsigned ShiftKey = 1 << 2;

struct KeyDownEntry {
    unsigned virtualKey;
    unsigned modifiers;
    const char* name;
};

struct KeyPressEntry {
    unsigned charCode;
    unsigned modifiers;
    const char* name;
};

static const KeyDownEntry keyDownEntries[] = {
    { VK_LEFT,   0,                  "MoveLeft"                                    },
    { VK_LEFT,   ShiftKey,           "MoveLeftAndModifySelection"                  },
    { VK_LEFT,   ControlKey,            "MoveWordLeft"                                },
    { VK_LEFT,   ControlKey | ShiftKey, "MoveWordLeftAndModifySelection"              },
    { VK_RIGHT,  0,                  "MoveRight"                                   },
    { VK_RIGHT,  ShiftKey,           "MoveRightAndModifySelection"                 },
    { VK_RIGHT,  ControlKey,            "MoveWordRight"                               },
    { VK_RIGHT,  ControlKey | ShiftKey, "MoveWordRightAndModifySelection"             },
    { VK_UP,     0,                  "MoveUp"                                      },
    { VK_UP,     ShiftKey,           "MoveUpAndModifySelection"                    },
    { VK_PRIOR,  ShiftKey,           "MovePageUpAndModifySelection"                },
    { VK_DOWN,   0,                  "MoveDown"                                    },
    { VK_DOWN,   ShiftKey,           "MoveDownAndModifySelection"                  },
    { VK_NEXT,   ShiftKey,           "MovePageDownAndModifySelection"              },
    { VK_PRIOR,  0,                  "MovePageUp"                                  },
    { VK_NEXT,   0,                  "MovePageDown"                                },
    { VK_HOME,   0,                  "MoveToBeginningOfLine"                       },
    { VK_HOME,   ShiftKey,           "MoveToBeginningOfLineAndModifySelection"     },
    { VK_HOME,   ControlKey,            "MoveToBeginningOfDocument"                   },
    { VK_HOME,   ControlKey | ShiftKey, "MoveToBeginningOfDocumentAndModifySelection" },

    { VK_END,    0,                  "MoveToEndOfLine"                             },
    { VK_END,    ShiftKey,           "MoveToEndOfLineAndModifySelection"           },
    { VK_END,    ControlKey,            "MoveToEndOfDocument"                         },
    { VK_END,    ControlKey | ShiftKey, "MoveToEndOfDocumentAndModifySelection"       },

    { VK_BACK,   0,                  "DeleteBackward"                              },
    { VK_BACK,   ShiftKey,           "DeleteToBeginningOfLine"                     },
    { VK_DELETE, 0,                  "DeleteForward"                               },
    { VK_BACK,   ControlKey,            "DeleteWordBackward"                          },
    { VK_DELETE, ControlKey,            "DeleteWordForward"                           },
	
    { 'B',       ControlKey,            "ToggleBold"                                  },
    { 'I',       ControlKey,            "ToggleItalic"                                },

    { VK_ESCAPE, 0,                  "Cancel"                                      },
    { VK_OEM_PERIOD, ControlKey,        "Cancel"                                      },
    { VK_TAB,    0,                  "InsertTab"                                   },
    { VK_TAB,    ShiftKey,           "InsertBacktab"                               },
    { VK_RETURN, 0,                  "InsertNewline"                               },
    { VK_RETURN, ControlKey,            "InsertNewline"                               },
    { VK_RETURN, AltKey,             "InsertNewline"                               },
    { VK_RETURN, ShiftKey,           "InsertNewline"                               },
    { VK_RETURN, AltKey | ShiftKey,  "InsertNewline"                               },

    // It's not quite clear whether clipboard shortcuts and Undo/Redo should be handled
    // in the application or in WebKit. We chose WebKit.
    { 'C',       ControlKey,            "Copy"                                        },
    { 'V',       ControlKey,            "Paste"                                       },
    { 'X',       ControlKey,            "Cut"                                         },
    { 'A',       ControlKey,            "SelectAll"                                   },
    { VK_INSERT, ControlKey,            "Copy"                                        },
    { VK_DELETE, ShiftKey,           "Cut"                                         },
    { VK_INSERT, ShiftKey,           "Paste"                                       },
    { 'Z',       ControlKey,            "Undo"                                        },
    { 'Z',       ControlKey | ShiftKey, "Redo"                                        },
};

static const KeyPressEntry keyPressEntries[] = {
    { '\t',   0,                  "InsertTab"                                   },
    { '\t',   ShiftKey,           "InsertBacktab"                               },
    { '\r',   0,                  "InsertNewline"                               },
    { '\r',   ControlKey,            "InsertNewline"                               },
    { '\r',   AltKey,             "InsertNewline"                               },
    { '\r',   ShiftKey,           "InsertNewline"                               },
    { '\r',   AltKey | ShiftKey,  "InsertNewline"                               },
};

static const char* interpretKeyEvent(const KeyboardEvent* evt)
{
    ASSERT(evt->type() == eventNames().keydownEvent || evt->type() == eventNames().keypressEvent);

    static HashMap<int, const char*>* keyDownCommandsMap = 0;
    static HashMap<int, const char*>* keyPressCommandsMap = 0;

    if (!keyDownCommandsMap) {
        keyDownCommandsMap = new HashMap<int, const char*>;
        keyPressCommandsMap = new HashMap<int, const char*>;

        for (size_t i = 0; i < std::size(keyDownEntries); ++i)
            keyDownCommandsMap->set(keyDownEntries[i].modifiers << 16 | keyDownEntries[i].virtualKey, keyDownEntries[i].name);

        for (size_t i = 0; i < std::size(keyPressEntries); ++i)
            keyPressCommandsMap->set(keyPressEntries[i].modifiers << 16 | keyPressEntries[i].charCode, keyPressEntries[i].name);
    }

    unsigned modifiers = 0;
    if (evt->shiftKey())
        modifiers |= ShiftKey;
    if (evt->altKey())
        modifiers |= AltKey;
    if (evt->ctrlKey())
        modifiers |= ControlKey;

    if (evt->type() == eventNames().keydownEvent) {
        int mapKey = modifiers << 16 | evt->keyCode();
        return mapKey ? keyDownCommandsMap->get(mapKey) : 0;
    }

    int mapKey = modifiers << 16 | evt->charCode();
    return mapKey ? keyPressCommandsMap->get(mapKey) : 0;
}

bool WebPage::handleEditingKeyboardEvent(WebCore::KeyboardEvent& event)
{
    auto* frame = downcast<WebCore::Node>(event.target())->document().frame();
    ASSERT(frame);

    auto* keyEvent = event.underlyingPlatformEvent();
    if (!keyEvent || keyEvent->isSystemKey())  // do not treat this as text input if it's a system key event
        return false;

    const char *interpretedEvent = interpretKeyEvent(&event);

    // if the whole document is editable, insert paragraphs instead of line breaks
    if (editable() && interpretedEvent && !strcmp(interpretedEvent, "InsertNewline"))
    {
        if (event.shiftKey())
            return frame->editor().insertLineBreak();
        else
            return frame->editor().insertParagraphSeparator();
    }

    auto command = frame->editor().command(String::fromUTF8(interpretedEvent));

    if (keyEvent->type() == PlatformEvent::Type::RawKeyDown) {
        // WebKit doesn't have enough information about mode to decide how commands that just insert text if executed via Editor should be treated,
        // so we leave it upon WebCore to either handle them immediately (e.g. Tab that changes focus) or let a keypress event be generated
        // (e.g. Tab that inserts a Tab character, or Enter).
        return !command.isTextInsertion() && command.execute(&event);
    }

    if (command.execute(&event))
        return true;

    // Don't insert null or control characters as they can result in unexpected behaviour
    if (event.charCode() < ' ')
        return false;

    return frame->editor().insertText(keyEvent->text(), &event);
}

bool WebPage::handleKeyEvent(const WebCore::PlatformKeyboardEvent& event)
{
	auto* frame = m_page->focusController().focusedOrMainFrame();
	if (!frame)
		return false;
	return frame->eventHandler().keyEvent(event);
}

bool WebPage::handleMouseEvent(WebCore::PlatformEvent::Type type, const WebCore::IntPoint& position, WebCore::MouseButton button, int clickCount)
{
	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame)
		return false;

	WebCore::PlatformMouseEvent event(position, position, button, type, clickCount, { }, WTF::WallTime::now(),
		type == WebCore::PlatformEvent::Type::MousePressed ? WebCore::ForceAtClick : 0.0, WebCore::SyntheticClickType::NoTap);
	auto& eventHandler = coreFrame->eventHandler();
	switch (type) {
	case WebCore::PlatformEvent::Type::MousePressed:
		return eventHandler.handleMousePressEvent(event).wasHandled();
	case WebCore::PlatformEvent::Type::MouseReleased:
		return eventHandler.handleMouseReleaseEvent(event).wasHandled();
	case WebCore::PlatformEvent::Type::MouseMoved:
		return eventHandler.mouseMoved(event).wasHandled();
	default:
		return false;
	}
}

bool WebPage::handleWheelEvent(const WebCore::IntPoint& position, float deltaX, float deltaY)
{
	return handleWheelEvent(position, deltaX, deltaY, 0, -1);
}

namespace {

// A wheel event that carries a touch gesture's time and, where the build has wheel phases, its
// phase. PlatformWheelEvent keeps both protected.
class GestureWheelEvent : public WebCore::PlatformWheelEvent {
public:
	GestureWheelEvent(const WebCore::IntPoint& position, float deltaX, float deltaY, int phase, double ageMs)
		: PlatformWheelEvent(position, position, deltaX, deltaY, deltaX / WebCore::Scrollbar::pixelsPerLineStep(),
			deltaY / WebCore::Scrollbar::pixelsPerLineStep(), WebCore::ScrollByPixelWheelEvent, false, false, false, false)
	{
		if (ageMs >= 0)
			m_timestamp = WTF::WallTime::now() - WTF::Seconds::fromMilliseconds(ageMs);
		if (phase)
			m_hasPreciseScrollingDeltas = true;
#if ENABLE(ASYNC_SCROLLING) || ENABLE(KINETIC_SCROLLING)
		using Phase = WebCore::PlatformWheelEventPhase;
		// None, Began, Changed, Ended, Momentum, MomentumEnded.
		switch (phase) {
		case 1:
			m_phase = Phase::Began;
			break;
		case 2:
			m_phase = Phase::Changed;
			break;
		case 3:
			m_phase = Phase::Ended;
			break;
		case 4:
			m_momentumPhase = Phase::Changed;
			break;
		case 5:
			m_momentumPhase = Phase::Ended;
			break;
		default:
			break;
		}
#endif
	}
};

}

bool WebPage::handleWheelEvent(const WebCore::IntPoint& position, float deltaX, float deltaY, int phase, double ageMs)
{
	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame)
		return false;

	WebCore::PlatformWheelEvent event = GestureWheelEvent(position, deltaX, deltaY, phase, ageMs);
	auto [result, steps] = coreFrame->eventHandler().handleWheelEvent(event, { WebCore::WheelEventProcessingSteps::SynchronousScrolling, WebCore::WheelEventProcessingSteps::BlockingDOMEventDispatch });
	UNUSED_VARIABLE(steps);
	if (result.wasHandled())
		return true;
	// The page's own scrollers declined, so the focused frame moves. That counts as used when its
	// position changed.
	auto* scrolled = m_page->focusController().focusedOrMainFrame();
	auto* scrolledLocal = scrolled;
	auto* scrolledView = scrolledLocal ? scrolledLocal->view() : nullptr;
	auto before = scrolledView ? scrolledView->scrollPosition() : WebCore::ScrollPosition();
	scrollBy(deltaX, deltaY, WebPageScrollByMode::Pixels, scrolled);
	return scrolledView && scrolledView->scrollPosition() != before;
}

bool WebPage::wantsRawPointer(const WebCore::IntPoint& position)
{
	auto* coreFrame = m_mainFrame->coreFrame();
	if (!coreFrame)
		return false;
	auto result = coreFrame->eventHandler().hitTestResultAtPoint(position, { WebCore::HitTestRequest::Type::ReadOnly,
		WebCore::HitTestRequest::Type::DisallowUserAgentShadowContent, WebCore::HitTestRequest::Type::AllowChildFrameContent });
	static NeverDestroyed<const AtomString> raw("data-gamepad-raw"_s);
	for (RefPtr element = result.innerNonSharedElement(); element; element = element->parentElementInComposedTree()) {
		if (element->hasAttribute(raw.get()))
			return true;
		auto* style = element->renderStyle();
		if (style && style->touchActions().contains(WebCore::TouchAction::None))
			return true;
	}
	return false;
}

void WebPage::onContextMenuItemSelected(unsigned action, const char *title)
{
	WebCore::ContextMenuAction cmaction = WebCore::ContextMenuAction(action);
	WTF::String wtftitle = WTF::String::fromUTF8(title);
	WebCore::Page *page = corePage();
	if (!page)
		return;
	page->contextMenuController().contextMenuItemSelected(cmaction, wtftitle);
}

WebCore::LocalFrame * WebPage::fromHitTest(WebCore::HitTestResult &hitTest) const
{
	return hitTest.innerNonSharedNode()->document().frame();
}

bool WebPage::hitTestImageToClipboard(WebCore::HitTestResult &hitTest) const
{
	auto* frame = fromHitTest(hitTest);

	if (frame)
	{
		Ref<Frame> protector(*frame);
		frame->editor().copyImage(hitTest);
	}

	return false;
}

bool WebPage::hitTestSaveImageToFile(WebCore::HitTestResult &, const WTF::String &) const
{
	return false;
}

void WebPage::hitTestReplaceSelectedTextWidth(WebCore::HitTestResult &hitTest, const WTF::String &text) const
{
	auto* frame = fromHitTest(hitTest);
	if (frame)
	{
		frame->editor().insertText(text, nullptr);
	}
}

void WebPage::hitTestCutSelectedText(WebCore::HitTestResult &hitTest) const
{
	auto* frame = fromHitTest(hitTest);
	if (frame)
	{
		frame->editor().command("Cut"_s).execute();
	}
}

void WebPage::hitTestCopySelectedText(WebCore::HitTestResult &hitTest) const
{
	auto* frame = fromHitTest(hitTest);
	if (frame)
	{
		frame->editor().command("Copy"_s).execute();
	}
}

void WebPage::hitTestPaste(WebCore::HitTestResult &hitTest) const
{
	auto* frame = fromHitTest(hitTest);
	if (frame)
	{
		frame->editor().command("Paste"_s).execute();
	}
}

void WebPage::hitTestSelectAll(WebCore::HitTestResult &hitTest) const
{
	auto* frame = fromHitTest(hitTest);
	if (frame)
	{
		frame->editor().command("SelectAll"_s).execute();
	}
}

void WebPage::hitTestSetImageFloat(WebCore::HitTestResult &hitTest, ContextMenuImageFloat imageFloat)
{
	WebCore::StyledElement *element = reinterpret_cast<WebCore::StyledElement*>(hitTest.targetElement());
	if (element && hitTest.image())
	{
		switch (imageFloat)
		{
		case ContextMenuImageFloat::Left:
			element->setInlineStyleProperty(CSSPropertyFloat, CSSValueLeft, IsImportant::Yes);
			break;
		case ContextMenuImageFloat::Right:
			element->setInlineStyleProperty(CSSPropertyFloat, CSSValueRight, IsImportant::Yes);
			break;
		default:
			element->setInlineStyleProperty(CSSPropertyFloat, CSSValueNone, IsImportant::Yes);
			break;
		}
	}
}

WebPage::ContextMenuImageFloat WebPage::hitTestImageFloat(WebCore::HitTestResult &hitTest) const
{
	WebCore::StyledElement *element = reinterpret_cast<WebCore::StyledElement*>(hitTest.targetElement());
	if (element && hitTest.image() && element->inlineStyle())
	{
		auto property = element->inlineStyle()->getPropertyValue(CSSPropertyFloat);
		if (equalIgnoringASCIICase(property, "left"_s))
			return ContextMenuImageFloat::Left;
		if (equalIgnoringASCIICase(property, "right"_s))
			return ContextMenuImageFloat::Right;
	}
	return ContextMenuImageFloat::None;
}

WTF::String WebPage::misspelledWord(WebCore::HitTestResult &hitTest)
{
	auto* frame = fromHitTest(hitTest);
	if (frame)
	{
		return frame->editor().misspelledWordAtCaretOrRange(hitTest.innerNode());
	}
	
	return WTF::String();
}

void WebPage::markWord(WebCore::HitTestResult &hitTest)
{
	auto* frame = fromHitTest(hitTest);
	if (frame)
	{
		VisibleSelection selection = frame->selection().selection();
		if (!selection.isContentEditable() || selection.isNone())
			return;

		frame->selection().moveTo(frame->visiblePositionForPoint(hitTest.roundedPointInInnerNodeFrame()));

	}
}

WTF::Vector<WTF::String> WebPage::misspelledWordSuggestions(WebCore::HitTestResult &hitTest)
{
	WTF::Vector<WTF::String> out;

	auto* frame = fromHitTest(hitTest);
	if (frame)
	{
		auto miss = frame->editor().misspelledWordAtCaretOrRange(hitTest.innerNode());
		WebEditorClient *client = reinterpret_cast<WebEditorClient *>(frame->editor().client());
		client->getGuessesForWord(miss, out);
	}

	return out;
}

void WebPage::learnMisspelled(WebCore::HitTestResult &hitTest)
{
	auto* frame = fromHitTest(hitTest);
	if (frame)
	{
		auto miss = frame->editor().misspelledWordAtCaretOrRange(hitTest.innerNode());
		frame->editor().textChecker()->learnWord(miss);
	}
}

void WebPage::ignoreMisspelled(WebCore::HitTestResult &hitTest)
{
	auto* frame = fromHitTest(hitTest);
	if (frame)
	{
		auto miss = frame->editor().misspelledWordAtCaretOrRange(hitTest.innerNode());
		frame->editor().textChecker()->ignoreWordInSpellDocument(miss);
	}
}

void WebPage::replaceMisspelled(WebCore::HitTestResult &hitTest, const WTF::String &replacement)
{
	auto* frame = fromHitTest(hitTest);
	if (frame)
	{
		VisibleSelection selection = frame->selection().selection();
		if (!selection.isContentEditable() || selection.isNone())
			return;

		VisibleSelection wordSelection(selection.base());
		wordSelection.expandUsingGranularity(TextGranularity::WordGranularity);
		auto wordRange = wordSelection.toNormalizedRange();
		if (!wordRange)
			return;

		frame->editor().replaceRangeForSpellChecking(*wordRange, replacement);
	}
}

bool WebPage::canUndo()
{
	if (m_page)
	{
		auto& focusController = m_page->focusController();
        auto* localFrame = dynamicDowncast<WebCore::LocalFrame>(focusController.focusedFrame());
        if (localFrame)
            return localFrame->editor().canUndo();
	}

	return false;
}

bool WebPage::canRedo()
{
	if (m_page)
	{
		auto& focusController = m_page->focusController();
        auto* localFrame = dynamicDowncast<WebCore::LocalFrame>(focusController.focusedFrame());
        if (localFrame)
            return localFrame->editor().canRedo();
	}

	return false;
}

void WebPage::undo()
{
	if (m_page)
	{
		auto& focusController = m_page->focusController();
        auto* localFrame = dynamicDowncast<WebCore::LocalFrame>(focusController.focusedFrame());
        if (localFrame)
            localFrame->editor().undo();
	}
}

void WebPage::redo()
{
	if (m_page)
	{
		auto& focusController = m_page->focusController();
        auto* localFrame = dynamicDowncast<WebCore::LocalFrame>(focusController.focusedFrame());
        if (localFrame)
            localFrame->editor().redo();
	}
}

void WebPage::setRootGraphicsLayer(WebCore::GraphicsLayer* graphicsLayer)
{
    m_graphicsLayer = graphicsLayer;
    m_compositeWanted = true;
}

void WebPage::setCompositing(bool compositing)
{
    m_compositing = compositing;
    auto& settings = m_page->settings();
    settings.setAcceleratedCompositingEnabled(compositing);
    settings.setAcceleratedCompositingForFixedPositionEnabled(compositing);
    // The whole page goes through the layers, the root included, so nothing paints outside them.
    settings.setForceCompositingMode(compositing);
    // An element that scrolls its overflow gets its contents on a layer that moves when it scrolls,
    // so a scroll step paints only what comes near the view rather than the element's whole box.
    settings.setAsyncOverflowScrollingEnabled(compositing);
    m_compositeWanted = true;
}

void WebPage::makeCompositeTargets(int width, int height)
{
    freeCompositeTargets();
    m_textureMapper = WebCore::TextureMapper::create();
    // TextureMapper clips through the stencil buffer of whatever it draws into, the way a GL
    // window has one.
    glGenRenderbuffers(1, &m_compositeDepthStencil);
    glBindRenderbuffer(GL_RENDERBUFFER, m_compositeDepthStencil);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, width, height);
    for (auto& target : m_compositeTargets) {
        glGenTextures(1, &target.texture);
        glBindTexture(GL_TEXTURE_2D, target.texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glGenFramebuffers(1, &target.framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.texture, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_compositeDepthStencil);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_compositeDepthStencil);
        target.shownUntil = 0;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    m_compositeWidth = width;
    m_compositeHeight = height;
    m_lastComposite = -1;
    m_shownComposite = -1;
}

void WebPage::freeCompositeTargets()
{
    if (!m_textureMapper)
        return;
    // The textures can't go while the screen may still read them.
    for (auto& target : m_compositeTargets) {
        if (target.shownUntil)
            GX2WaitTimeStamp(target.shownUntil);
        glDeleteFramebuffers(1, &target.framebuffer);
        glDeleteTextures(1, &target.texture);
        target = { };
    }
    glDeleteRenderbuffers(1, &m_compositeDepthStencil);
    m_compositeDepthStencil = 0;
    m_textureMapper = nullptr;
    m_lastComposite = -1;
    m_shownComposite = -1;
}

bool WebPage::composite()
{
    auto* coreFrame = m_mainFrame->coreFrame();
    if (!m_compositing || !coreFrame || !coreFrame->view())
        return false;
    auto* frameView = coreFrame->view();
    auto start = MonotonicTime::now();

    // Layout, the rendering update, the layers taking what changed and the update's finalizing
    // run in this order, and that covers a flush WebCore asked for too.
    m_frameWanted = false;
    m_needsCompositingFlush = false;
    m_page->layoutIfNeeded();
    m_page->updateRendering();
    frameView->flushCompositingStateIncludingSubframes();
    OptionSet<FinalizeRenderingUpdateFlags> flags;
    flags.add(FinalizeRenderingUpdateFlags::ApplyScrollingTreeLayerPositions);
    m_page->finalizeRenderingUpdate(flags);
    auto updated = MonotonicTime::now();

    if (!m_graphicsLayer || (!m_compositeWanted && !m_compositeAnimating))
        return false;
    // Until the screen has shown the last texture drawn, it may still be showing the other one.
    if (m_lastComposite >= 0 && m_shownComposite != m_lastComposite)
        return false;
    m_compositeWanted = false;

    auto size = frameView->size();
    if (size.isEmpty())
        return false;
    if (!m_textureMapper || size.width() != m_compositeWidth || size.height() != m_compositeHeight)
        makeCompositeTargets(size.width(), size.height());
    int next = m_lastComposite < 0 ? 0 : 1 - m_lastComposite;
    auto& target = m_compositeTargets[next];
    if (target.shownUntil) {
        GX2WaitTimeStamp(target.shownUntil);
        target.shownUntil = 0;
    }

    auto& root = downcast<WebCore::GraphicsLayerTextureMapper>(*m_graphicsLayer);
    auto& layer = root.layer();
    // Where each layer lands this frame, animations included, so each gets painted only near the
    // view.
    layer.applyAnimationsRecursively(MonotonicTime::now());
    layer.prepareForPainting(*m_textureMapper);
    // The breaker sees the player's counts before the paint that might use the workers.
    WebCore::PaintWorkers::poll();
    auto before = WebCore::GLESWiiU::counts();
    WebCore::GraphicsLayerTextureMapper::takePaintReport();
    auto paintStart = MonotonicTime::now();
    root.updateBackingStoreIncludingSubLayers(*m_textureMapper, WebCore::FloatRect(0, 0, size.width(), size.height()));
    auto painted = MonotonicTime::now();
    auto after = WebCore::GLESWiiU::counts();
    auto report = WebCore::GraphicsLayerTextureMapper::takePaintReport();
    glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
    glViewport(0, 0, size.width(), size.height());
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    glClearStencil(0);
    glStencilMask(0xff);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    m_textureMapper->beginPainting(WebCore::TextureMapper::FlipY::Yes);
    // The layer the video's box has clears it out of everything under it as it's drawn.
    WebCore::findVideoHoleLayer();
    layer.paint(*m_textureMapper);
    m_textureMapper->endPainting();
    WebCore::FloatRect videoBox;
    if (WebCore::takeVideoHoleBox(videoBox))
        m_compositedVideoBox = WebCore::enclosingIntRect(videoBox);
    else
        m_compositedVideoBox = std::nullopt;
    // Out of the color cache, for the screen to read.
    glFlush();
    CompositeCosts costs;
    costs.update = (updated - start).milliseconds();
    costs.paint = (painted - paintStart).milliseconds();
    costs.draw = (MonotonicTime::now() - painted).milliseconds();
    auto drawn = WebCore::GLESWiiU::counts();
    costs.draws = drawn.draws - before.draws;
    costs.contextStates = drawn.contextStates - before.contextStates;
    costs.paintedTiles = after.uploads - before.uploads;
    costs.paintedPixels = after.uploadedPixels - before.uploadedPixels;
    costs.gpuWaits = after.gpuWaits - before.gpuWaits;
    costs.layersPainted = report.layers;
    costs.wholeLayersPainted = report.wholeLayers;
    costs.newOrResizedLayersPainted = report.newOrResizedLayers;
    costs.biggestPaintWidth = report.biggestPaint.width();
    costs.biggestPaintHeight = report.biggestPaint.height();
    costs.biggestPaintLayerWidth = report.biggestPaintLayer.width();
    costs.biggestPaintLayerHeight = report.biggestPaintLayer.height();
    costs.biggestPaintLayerName = report.biggestPaintLayerName;
    costs.paintAlloc = report.split.alloc.milliseconds();
    costs.paintWalk = report.split.walk.milliseconds();
    costs.paintRecord = report.split.record.milliseconds();
    costs.paintReplay = report.split.replay.milliseconds();
    costs.paintGlyphs = report.split.glyphs.milliseconds();
    costs.paintOperations = report.split.operations;
    costs.uploadWait = after.uploadWait - before.uploadWait;
    costs.uploadCopy = after.uploadCopy - before.uploadCopy;
    costs.uploadFlush = after.uploadFlush - before.uploadFlush;
    costs.tilesInPlace = after.inPlaceUploads - before.inPlaceUploads;
    costs.tilesThroughBuffer = report.split.buffered;
    costs.tilesInView = report.tiles.inView;
    costs.tilesNearView = report.tiles.nearView;
    costs.tilesWaiting = report.tiles.waiting;
    // Tiles near the view that wait get painted in the composites after this one.
    if (report.tiles.waiting)
        m_compositeWanted = true;
    countLayers(*m_graphicsLayer, costs);
    m_lastCompositeCosts = costs;
    m_compositeAnimating = layer.descendantsOrSelfHaveRunningAnimations();
    // A target whose image couldn't be allocated has nothing for the screen to show or acknowledge,
    // so the last one stays up and the next frame tries again.
    if (!WebCore::GLESWiiU::texture(target.texture)) {
        static unsigned missed;
        if (!(missed++ % 60))
            OSReport("web: composite target %d has no image, %u times, keeping the last composite\n", next, missed);
        m_compositeWanted = true;
        return false;
    }
    m_lastComposite = next;
    return true;
}

const GX2Texture* WebPage::compositedTexture() const
{
    return m_lastComposite < 0 ? nullptr : WebCore::GLESWiiU::texture(m_compositeTargets[m_lastComposite].texture);
}

void WebPage::countLayers(const WebCore::GraphicsLayer& layer, CompositeCosts& costs)
{
    ++costs.layers;
    auto size = layer.size();
    if (layer.drawsContent()) {
        ++costs.paintingLayers;
        if (size.width() * size.height() > float(costs.biggestLayerWidth) * costs.biggestLayerHeight) {
            costs.biggestLayerWidth = size.width();
            costs.biggestLayerHeight = size.height();
        }
    }
    for (auto& child : layer.children())
        countLayers(child, costs);
}

void WebPage::compositedTextureShown(const GX2Texture* texture, uint64_t timestamp)
{
    for (int index = 0; index < 2; ++index) {
        auto& target = m_compositeTargets[index];
        if (!texture || WebCore::GLESWiiU::texture(target.texture) != texture)
            continue;
        target.shownUntil = std::max(target.shownUntil, timestamp);
        m_shownComposite = index;
    }
}

void WebPage::localStorageCreated(WebCore::Storage* storage)
{
    if (storage && _fLocalStorageCreated)
    {
        _fLocalStorageCreated(storage);
    }
}

} // namespace

namespace WebCore {

FloatRect screenRect(Widget* widget)
{
    auto page = widget->root()->frame().page();
    auto webPage = WebKit::kit(page);

    if (webPage && webPage->screenWidth() > 0)
    {
        return { 0, 0, float(webPage->screenWidth()), float(webPage->screenHeight()) };
    }
    
	return { 0, 0, 844, 390 };
}

} // namespace
