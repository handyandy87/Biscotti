#include "WebKit.h"
#include "WebProcess.h"
#include "WebPage.h"
#include "WebFrame.h"

// todo: check why it isn't enabled inside WebKitLegacy
#ifdef ENABLE_CONTENT_EXTENSIONS
#undef ENABLE_CONTENT_EXTENSIONS
#endif
#define ENABLE_CONTENT_EXTENSIONS 1

#include <WebCore/GCController.h>
#include <WebCore/FontCache.h>
#include <WebCore/MemoryCache.h>
#include <WebCore/MemoryRelease.h>
#include <WebCore/CacheStorageProvider.h>
#include <WebCore/BackForwardCache.h>
#include <WebCore/CommonVM.h>
#include <WebCore/CurlCacheManager.h>
#include <WebCore/ProcessWarming.h>
#include <WebCore/DocumentLoader.h>
#include <WebCore/LocalDOMWindow.h>
#include <WebCore/FrameLoader.h>
#include <WebCore/FontCascade.h>
#include <WebCore/PageDebugger.h>
#include <wtf/Language.h>
#include <wtf/ProcessPrivilege.h>
#include <wtf/RunLoop.h>
#include <wtf/SystemTracing.h>
#include <wtf/URLParser.h>
#include <wtf/text/StringHash.h>
#include <JavaScriptCore/VM.h>
#include <JavaScriptCore/Heap.h>
#include <JavaScriptCore/JSLock.h>
#include <JavaScriptCore/MemoryStatistics.h>
#include <WebCore/CrossOriginPreflightResultCache.h>
#include <WebCore/ResourceLoadInfo.h>
#include <WebCore/CurlContext.h>
#include <WebCore/HTMLMediaElement.h>
#include <WebCore/HstsStoreWiiU.h>
#include <WebCore/WebStorageMemoryWiiU.h>
#include <WebCore/FrameDestructionObserverInlines.h>
#include <WebCore/Page.h>
#include <WebCore/WebLockRegistry.h>
#include "NetworkStorageSessionMap.h"
#include "WebDatabaseProvider.h"
#include "WebStorageNamespaceProvider.h"
#include "WebPlatformStrategies.h"
#include "WebFrameNetworkingContext.h"
#include "storage/WebStorageTrackerClient.h"
#if HAS_CACHE_STORAGE
#include "cache/WebCacheStorageProvider.h"
#include "cache/CacheStorageEngineConnection.h"
#endif
#include "StorageTracker.h"
#include "StorageBudget.h"
#include "BiscottiLog.h"
#include <WebCore/PageConsoleClient.h>
#include <WebCore/DeprecatedGlobalSettings.h>
#include <WebCore/DataURLDecoder.h>
#include <wiiucompat.h>
#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <wtf/MainThread.h>
#include <wtf/MonotonicTime.h>
#include <wtf/NeverDestroyed.h>

using namespace WebCore;
using namespace WTF;
using namespace JSC;

namespace WebCore {
    void setCookieJarPath(const String& path);
}

namespace WebKit {

WebProcess::WebProcess()
	: m_sessionID(PAL::SessionID::defaultSessionID())
#if HAS_CACHE_STORAGE
	, m_cacheStorageProvider(WebCacheStorageProvider::create())
    , m_cacheStorageEngineConnection(CacheStorageEngineConnection::create())
#endif
    , m_networkSession(NetworkSession::create())
{
}

WebProcess& WebProcess::singleton()
{
    static WebProcess process;
    return process;
}

class DownloadsNetworkingContext : public NetworkingContext {
public:
    static Ref<DownloadsNetworkingContext> create()
    {
        return adoptRef(*new DownloadsNetworkingContext());
    }

    bool shouldClearReferrerOnHTTPSToHTTPRedirect() const override
    {
		return true;
    }
	NetworkStorageSession* storageSession() const
	{
		return &NetworkStorageSessionMap::defaultStorageSession();
	}
protected:
    DownloadsNetworkingContext()
    {
    }
};

// WebCore's own images, like missingImage, as PNGs from the resource folder, read once at startup.
// The folder is /vol/content, and a read from there while running holds every core's file calls
// up behind Aroma's lock.
static HashMap<String, Vector<uint8_t>>& resourceImages()
{
	static NeverDestroyed<HashMap<String, Vector<uint8_t>>> images;
	return images;
}

void WebProcess::initialize(const String& dataDirectory, const String& resourceDirectory, const String& sharedDataDirectory)
{
    WTF::initializeMainThread();

	m_dataDirectory = dataDirectory;
	m_resourceDirectory = resourceDirectory;

    auto profile = FileSystemImpl::fileSystemRepresentation(dataDirectory);
    auto shared = FileSystemImpl::fileSystemRepresentation(sharedDataDirectory);
    auto warning = [](const std::string& line) { Biscotti::Log::warning("%s", line.c_str()); };
    auto budget = Biscotti::StorageBudget::bytes(getenv("STORAGE_BUDGET_MB"), warning);
    m_storageBudgetBytes = budget;
    Biscotti::StorageBudget::Result swept;
    swept.complete = Biscotti::StorageBudget::purge(std::string(profile.data()) + "/Cache-trash", swept.removed);
    swept.complete = Biscotti::StorageBudget::purge(std::string(profile.data()) + "/Storage-trash", swept.removed) && swept.complete;
    if (swept.removed)
        unlink((std::string(profile.data()) + Biscotti::StorageBudget::totalsName).c_str());
    auto survey = Biscotti::StorageBudget::profiles(shared.data(), profile.data(),
        [](const std::string& line) { Biscotti::Log::info("%s", line.c_str()); }, wiiu_files_fsync_here);
    auto storage = Biscotti::StorageBudget::prepare(profile.data(), budget, warning, &survey, swept, true);
    m_indexedDBQuota = std::make_shared<Biscotti::StorageQuota::OriginQuota>(
        Biscotti::StorageQuota::limits(budget).indexedDB, storage.after, std::move(storage.indexedDB));
    wiiu_files_watch_storage(profile.data());

	for (auto& name : FileSystemImpl::listDirectory(resourceDirectory)) {
		if (!name.endsWith(".png"_s))
			continue;
		if (auto contents = FileSystemImpl::readEntireFile(FileSystemImpl::pathByAppendingComponent(resourceDirectory, name)))
			resourceImages().set(name.left(name.length() - 4), WTFMove(*contents));
	}

	// Cookies go in the data folder, so a page that signed in stays signed in across starts. Before
	// anything opens the cookie jar.
	setCookieJarPath(makeString(m_dataDirectory, "/cookie.jar.db"_s));

	// The HSTS cache is a file there too, written through the SD card writer.
	auto hstsPath = FileSystemImpl::fileSystemRepresentation(makeString(m_dataDirectory, "/hsts.txt"_s));
	wiiu_recover_file(hstsPath.data());
	WebCore::HstsStore::configure(hstsPath.data(), [](const char* path, const void* data, size_t length) {
		wiiu_writer_save(path, data, length);
	});

//	GCController::singleton().setJavaScriptGarbageCollectorTimerEnabled(true);

	WebPlatformStrategies::initialize();

    // WebKitGTK overrides this - fixes ligatures by enforcing harfbuzz runs
    // so replacements like 'home' -> home icon from a font work with this enabled
    // MOVED to settings, using Complex by default can be very slow
    //WebCore::FontCascade::setCodePath(WebCore::FontCascade::CodePath::Complex);
 
	m_dummyNetworkingContext = DownloadsNetworkingContext::create();

    auto storageDirectory = makeString(m_dataDirectory, "/WebStorage"_s);
    WTF::FileSystemImpl::makeAllDirectories(storageDirectory);
    WebKit::StorageTracker::initializeTracker(storageDirectory, WebStorageTrackerClient::sharedWebStorageTrackerClient());

//    SharedWorkerProvider::setSharedProvider(WebSharedWorkerProvider::singleton());

}

void WebProcess::terminate(const std::function<void(const char*, const char*, const std::function<void()>&)>& step)
{
	m_terminating = true;
	// Cache fills queued ahead of the saves below would make them wait their turn, a card write at a time.
	step("dropping queued cache writes", "cache writes dropped", [] { wiiu_writer_drop_cache(); });
	step("dispatching unload events", "unload events dispatched", [] { WebCore::LocalDOMWindow::dispatchAllPendingUnloadEvents(); });
	step("stopping the network thread", "network thread stopped", [] { WebCore::CurlContext::singleton().stopThread(); });
	step("closing cookie storage", "cookie storage closed", [] { NetworkStorageSessionMap::destroyAllSessions(); });
	step("closing local storage", "local storage closed", [] { WebStorageNamespaceProvider::closeLocalStorage(); });
	step("saving the disk cache", "disk cache saved", [] { CurlCacheManager::singleton().setStorageSizeLimit(0); });
	step("stopping the data URL decoder", "data URL decoder stopped", [] { WebCore::DataURLDecoder::shutdownDecodePipeline(); });
	step("closing cache storage", "cache storage closed", [this] { m_networkSession->shutdown(); });
	step("waiting for threads", "done waiting for threads", [this] { waitForThreads(); });
	// Everything the engine handed the SD card writer, the disk cache's files and index included.
	step("stopping the SD card writer", "SD card writer stopped", [] { wiiu_writer_stop(); });
	// The process ends right after this, and the OS takes the memory back. A collection here only
	// runs destructors of objects nothing reads again, and on a big page it took over a second.
	// WEBKIT_EXIT_GC=1 runs it for a diagnosis run that wants the finalizers.
	step("collecting garbage", "garbage collected", [] {
		const char* value = getenv("WEBKIT_EXIT_GC");
		if (value && *value && *value != '0')
			GCController::singleton().garbageCollectNow();
		else
			OSReport("exit: final collection skipped (WEBKIT_EXIT_GC=1 runs it)\n");
	});
//    FontCache::singleton().invalidate(); // trashes memory like fuck on https://testdrive-archive.azurewebsites.net/Graphics/CanvasPinball/default.html
	step("emptying the memory cache", "memory cache emptied", [] { MemoryCache::singleton().setDisabled(true); });
    step("saving storage totals", "storage totals saved", [this] {
        if (!WebStorageMemoryWiiU::finalSyncsRunning()) {
            uint64_t generation = wiiu_files_storage_generation();
            Biscotti::StorageBudget::remember(FileSystemImpl::fileSystemRepresentation(m_dataDirectory).data(), wiiu_files_fsync_here);
            wiiu_files_seal_storage_totals(generation);
        }
    });
}

WebProcess::~WebProcess()
{
}

void WebProcess::waitForThreads()
{
    // The network thread, the SD card writer and the image decoder have their own stop steps that
    // join them, and the last two are OS threads that are never in WTF's list. What this waits for
    // is the local storage thread closing its database, and curl's thread leaving the list. The
    // threads the engine keeps for its whole life (the stream and disk cache threads, the JS trap
    // sender) never leave it, so the wait ends once the count has held for kSettle. Local storage's
    // final syncs are waited for on their own count, up to kSyncLimit, since a slow one doesn't
    // change the thread count. It pumps the run loop the threads post back to.
    constexpr auto kSettle = 250_ms;
    constexpr auto kLimit = 1000_ms;
    constexpr auto kSyncLimit = 3000_ms;
    auto count = [] {
        Locker lock(Thread::allThreadsLock());
        return Thread::allThreads().size();
    };
    auto start = MonotonicTime::now();
    auto changed = start;
    unsigned first = count();
    unsigned last = first;
    int syncs = WebStorageMemoryWiiU::finalSyncsRunning();
    while (last || syncs > 0) {
        auto now = MonotonicTime::now();
        bool threadsDone = !last || now - changed >= kSettle || now - start >= kLimit;
        if (threadsDone && (syncs <= 0 || now - start >= kSyncLimit))
            break;
        WTF::sleep(25_ms);
        RunLoop::currentSingleton().iterate();
        unsigned current = count();
        if (current != last) {
            last = current;
            changed = MonotonicTime::now();
        }
        syncs = WebStorageMemoryWiiU::finalSyncsRunning();
    }
    OSReport("exit: threads %u at the start, %u left, %.0f ms (%s)\n", first, last,
        (MonotonicTime::now() - start).milliseconds(), last ? "the rest stay for the life of the process" : "all stopped");
    if (syncs > 0)
        OSReport("exit: %d local storage syncs still running after %.0f ms, stopping the writer anyway\n", syncs,
            kSyncLimit.milliseconds());
}

void WebProcess::iterate()
{
	RunLoop::currentSingleton().iterate();
}

void WebProcess::dispatchAllEvents()
{
	WebCore::LocalDOMWindow::dispatchAllPendingBeforeUnloadEvents();
}

WebPage* WebProcess::webPage(WebCore::PageIdentifier pageID) const
{
    return m_pageMap.get(pageID);
}

void WebProcess::createWebPage(WebCore::PageIdentifier pageID, WebPageCreationParameters&& parameters)
{
    auto result = m_pageMap.add(pageID, nullptr);
//    auto oldPageID = parameters.oldPageID ? parameters.oldPageID.value() : pageID;
    if (result.isNewEntry) {
        ASSERT(!result.iterator->value);
        result.iterator->value = WebPage::create(pageID, WTFMove(parameters));
        if (!m_userStyleSheet.isEmpty())
            result.iterator->value->loadUserStyleSheet(m_userStyleSheet);

 		ProcessWarming::prewarmGlobally();

// Balanced by an enableTermination in removeWebPage.
//        disableTermination();
    }
    else
    {
//        result.iterator->value->reinitializeWebPage(WTFMove(parameters));
	}
}

void WebProcess::removeWebPage(WebCore::PageIdentifier pageID)
{
    ASSERT(m_pageMap.contains(pageID));
 //   pageWillLeaveWindow(pageID);
    m_pageMap.remove(pageID);
}

WebPage* WebProcess::focusedWebPage() const
{
    return 0;

}

WebPage* WebProcess::webPageForHost(const WTF::String &host)
{
	for (auto& webpage : m_pageMap.values())
	{
		auto url = webpage->topLevelFrame().url();
		if (equalIgnoringASCIICase(host, url.host().toString()))
		{
			return webpage.get();
		}
	}
	
	return nullptr;
}

void WebProcess::returnedFromConstrainedRunLoop()
{
	iterate();

	for (auto& object : m_pageMap.values())
	{
		object->invalidate();
	}
}

WebFrame* WebProcess::webFrame(WebCore::FrameIdentifier frameID) const
{
    return m_frameMap.get(frameID);
}

void WebProcess::addWebFrame(WebCore::FrameIdentifier frameID, WebFrame* frame)
{

	// fallbacks if WkSettings weren't applied yet
	if (!m_hasSetCacheModel)
		setCacheModel(CacheModel::PrimaryWebBrowser);

	if (ms_diskCacheSizeUninitialized == m_diskCacheSize)
		setDiskCacheSize(ms_diskCacheSizeUninitialized);

    m_frameMap.set(frameID, frame);
}

void WebProcess::removeWebFrame(WebCore::FrameIdentifier frameID)
{

    m_frameMap.remove(frameID);
}

static void fromCountedSetToDebug(TypeCountSet* countedSet, WTF::TextStream& ss)
{
    TypeCountSet::const_iterator end = countedSet->end();
    for (TypeCountSet::const_iterator it = countedSet->begin(); it != end; ++it)
    {
		const char *key = it->key;
        ss << key << " :" << it->value; ss.nextLine();;
	}
}

static void getWebCoreMemoryCacheStatistics(WTF::TextStream& ss)
{
    String imagesString("Images"_s);
    String cssString("CSS"_s);
    String xslString("XSL"_s);
    String javaScriptString("JavaScript"_s);
	
    MemoryCache::Statistics memoryCacheStatistics = MemoryCache::singleton().getStatistics();
	
	ss << "Images count " << memoryCacheStatistics.images.count << " size " << memoryCacheStatistics.images.size << " liveSize " << memoryCacheStatistics.images.liveSize << " decodedSize " << memoryCacheStatistics.images.decodedSize; ss.nextLine();;

	ss << "CSS Sheets count " << memoryCacheStatistics.cssStyleSheets.count << " size " << memoryCacheStatistics.cssStyleSheets.size << " liveSize " << memoryCacheStatistics.cssStyleSheets.liveSize << " decodedSize " << memoryCacheStatistics.cssStyleSheets.decodedSize; ss.nextLine();;

	ss << "XSL Sheets count " << memoryCacheStatistics.xslStyleSheets.count << " size " << memoryCacheStatistics.xslStyleSheets.size << " liveSize " << memoryCacheStatistics.xslStyleSheets.liveSize << " decodedSize " << memoryCacheStatistics.xslStyleSheets.decodedSize; ss.nextLine();;

	ss << "Scripts count " << memoryCacheStatistics.scripts.count << " size " << memoryCacheStatistics.scripts.size << " liveSize " << memoryCacheStatistics.scripts.liveSize << " decodedSize " << memoryCacheStatistics.scripts.decodedSize; ss.nextLine();;
}

void WebProcess::dumpWebCoreStatistics()
{
    GCController::singleton().garbageCollectNow();

	WTF::TextStream ss;
	
    // Gather JavaScript statistics.
    {
        JSLockHolder lock(commonVM());
        ss << "JavaScriptObjectsCount " << commonVM().heap.objectCount(); ss.nextLine();;
        ss << "JavaScriptGlobalObjectsCount " << commonVM().heap.globalObjectCount(); ss.nextLine();;
        ss << "JavaScriptProtectedObjectsCount " << commonVM().heap.protectedObjectCount(); ss.nextLine();;
        ss << "JavaScriptProtectedGlobalObjectsCount " << commonVM().heap.protectedGlobalObjectCount(); ss.nextLine();;

        uint64_t javaScriptHeapSize = commonVM().heap.size();
        ss << "JavaScriptHeapSize " << javaScriptHeapSize; ss.nextLine();;
        ss << "JavaScriptFreeSize " << (commonVM().heap.capacity() - javaScriptHeapSize); ss.nextLine();;
    }

    WTF::FastMallocStatistics fastMallocStatistics = WTF::fastMallocStatistics();
    ss << "FastMallocReservedVMBytes " << fastMallocStatistics.reservedVMBytes; ss.nextLine();;
    ss << "FastMallocCommittedVMBytes " << fastMallocStatistics.committedVMBytes; ss.nextLine();;
    ss << "FastMallocFreeListBytes " << fastMallocStatistics.freeListBytes; ss.nextLine();;
	
    // Gather font statistics.
//    auto& fontCache = FontCache::singleton();
//    ss << "CachedFontDataCount " << fontCache.fontCount(); ss.nextLine();;
//    ss << "CachedFontDataInactiveCount " << fontCache.inactiveFontCount(); ss.nextLine();;
	
    // Gather glyph page statistics.
//    ss << "GlyphPageCount " << GlyphPage::count(); ss.nextLine();;
	
    // Get WebCore memory cache statistics
    getWebCoreMemoryCacheStatistics(ss);
	
    WTFLogAlways("%s", ss.release().utf8().data());
}

void reactOnMemoryPressureInWebKit()
{
	WebProcess::singleton().clearResourceCaches();
}

void WebProcess::garbageCollectJavaScriptObjects()
{
    GCController::singleton().garbageCollectNow();
}

Ref<WebCore::LocalWebLockRegistry> WebProcess::getOrCreateWebLockRegistry(bool isPrivateBrowsingEnabled)
{
    static NeverDestroyed<WeakPtr<WebCore::LocalWebLockRegistry>> defaultRegistry;
    static NeverDestroyed<WeakPtr<WebCore::LocalWebLockRegistry>> privateRegistry;
    auto& existingRegistry = isPrivateBrowsingEnabled ? privateRegistry : defaultRegistry;
    if (existingRegistry.get())
        return *existingRegistry.get();
    auto registry = WebCore::LocalWebLockRegistry::create();
    existingRegistry.get() = registry;
    return registry;
}

void WebProcess::clearResourceCaches()
{
    // Toggling the cache model like this forces the cache to evict all its in-memory resources.
    CacheModel cacheModel = m_cacheModel;
    setCacheModel(CacheModel::DocumentViewer);
    setCacheModel(cacheModel);

    MemoryCache::singleton().evictResources();

    // Empty the cross-origin preflight cache.
    CrossOriginPreflightResultCache::singleton().clear();
}

void WebProcess::setCacheModel(CacheModel cacheModel)
{
    if (m_hasSetCacheModel && (cacheModel == m_cacheModel))
        return;

    m_cacheModel = cacheModel;

    unsigned cacheTotalCapacity = 0;
    unsigned cacheMinDeadCapacity = 0;
    unsigned cacheMaxDeadCapacity = 0;
    Seconds deadDecodedDataDeletionInterval;
    unsigned pageCacheSize = 0;

    calculateMemoryCacheSizes(cacheModel, cacheTotalCapacity, cacheMinDeadCapacity, cacheMaxDeadCapacity, deadDecodedDataDeletionInterval, pageCacheSize);

    auto& memoryCache = MemoryCache::singleton();
    memoryCache.setCapacities(cacheMinDeadCapacity, cacheMaxDeadCapacity, cacheTotalCapacity);
    memoryCache.setDeadDecodedDataDeletionInterval(deadDecodedDataDeletionInterval);
    BackForwardCache::singleton().setMaxSize(pageCacheSize);

    m_hasSetCacheModel = true;
}

// The disk cache is on the SD card, which is slow and holds everything else too.
static constexpr int64_t maxDiskCacheBytes = 32 * 1024 * 1024;

int64_t WebProcess::maxDiskCacheSize() const
{
	return maxDiskCacheBytes;
}

void WebProcess::setDiskCacheSize(int64_t sizeMax)
{
	bool wasUnset = ms_diskCacheSizeUninitialized == m_diskCacheSize;
	m_diskCacheSize = std::min<int64_t>(sizeMax, maxDiskCacheBytes);
	CurlCacheManager::singleton().setStorageSizeLimit(m_diskCacheSize);
	if (wasUnset && m_diskCacheSize > 0)
		CurlCacheManager::singleton().setCacheDirectory(makeString(m_dataDirectory, "/Cache"_s));
}

void WebProcess::setCookieJarPath(const String& path)
{
    WebCore::setCookieJarPath(path);
}

void WebProcess::setUserStyleSheet(const String& url)
{
    m_userStyleSheet = url;
    for (auto& page : m_pageMap.values()) {
        if (page)
            page->loadUserStyleSheet(url);
    }
}

bool WebProcess::shouldAllowRequest(const char *url, const char *mainPageHost, WebCore::DocumentLoader& loader)
{
	if (!m_adFilter)
		return true;
	RefPtr frame = loader.frame();
	WebFrame *webFrame = frame ? WebFrame::fromCoreFrame(*frame) : nullptr;
	WebPage *page = webFrame ? webFrame->page() : nullptr;
	if (page && !page->adBlockingEnabled())
		return true;
	if (!m_adFilter->filter.matches(url, ABP::FONoFilterOption, mainPageHost))
		return true;
	m_blockedRequests++;
	if (page)
		page->countBlockedRequest();
	return false;
}

// Touches nothing of the process's, so it runs on any thread.
std::unique_ptr<WebProcess::AdFilter> WebProcess::loadAdFilter(const String& path, const String& dataDirectory, String& what)
{
	auto size = FileSystemImpl::fileSize(path);
	if (!size || !*size) {
		what = makeString("no list at "_s, path);
		return nullptr;
	}
	auto adFilter = std::make_unique<AdFilter>();
	// A list this parser already serialized, on the Mac or here, loads as it is: parsing EasyList is
	// seconds of work.
	if (path.endsWith(".dat"_s)) {
		auto serialized = FileSystemImpl::readEntireFile(path);
		if (!serialized) {
			what = makeString("can't read "_s, path);
			return nullptr;
		}
		adFilter->data.append(std::span { reinterpret_cast<const char *>(serialized->span().data()), serialized->size() });
		adFilter->data.append(0);
		adFilter->filter.deserialize(adFilter->data.mutableSpan().data());
		what = makeString("serialized, "_s, serialized->size() / 1024, " KiB"_s);
		return adFilter;
	}
	// What a list parses to is kept under a name made of the list's size and date, so a new list gets
	// parsed again.
	auto modified = FileSystemImpl::fileModificationTime(path);
	auto cacheDirectory = makeString(dataDirectory, "/AdFilter"_s);
	FileSystemImpl::makeAllDirectories(cacheDirectory);
	auto cachePath = makeString(cacheDirectory, '/', *size, '-', modified ? static_cast<int64_t>(modified->secondsSinceEpoch().seconds()) : 0, ".dat"_s);
	wiiu_recover_file(FileSystemImpl::fileSystemRepresentation(cachePath).data());
	if (auto cached = FileSystemImpl::readEntireFile(cachePath); cached && !cached->isEmpty()) {
		adFilter->data.append(std::span { reinterpret_cast<const char *>(cached->span().data()), cached->size() });
		adFilter->data.append(0);
		adFilter->filter.deserialize(adFilter->data.mutableSpan().data());
		what = makeString("from the cache, "_s, cached->size() / 1024, " KiB"_s);
		return adFilter;
	}

	auto list = FileSystemImpl::readEntireFile(path);
	if (!list) {
		what = makeString("can't read "_s, path);
		return nullptr;
	}
	// The parser wants a terminated string, and copies what it keeps.
	{
		Vector<char> text;
		text.append(std::span { reinterpret_cast<const char *>(list->span().data()), list->size() });
		text.append(0);
		adFilter->filter.parse(text.mutableSpan().data());
	}

	int serializedSize = 0;
	char *serialized = adFilter->filter.serialize(&serializedSize, false);
	// Only the newest list's is worth keeping. The SD card writer removes the others and saves this
	// one through a .new file, so a save that gets cut off never leaves half a cache to load.
	for (auto& name : FileSystemImpl::listDirectory(cacheDirectory))
		wiiu_writer_remove(FileSystemImpl::fileSystemRepresentation(FileSystemImpl::pathByAppendingComponent(cacheDirectory, name)).data());
	if (serialized && serializedSize > 0)
		wiiu_writer_save(FileSystemImpl::fileSystemRepresentation(cachePath).data(), serialized, serializedSize);
	delete[] serialized;
	what = makeString("parsed "_s, list->size() / 1024, " KiB, what it made handed to the SD card writer"_s);
	return adFilter;
}

String WebProcess::setAdFilterList(const String& path)
{
	++m_adFilterGeneration;
	m_adFilter = nullptr;
	if (path.isEmpty())
		return "off"_s;
	String what;
	m_adFilter = loadAdFilter(path, m_dataDirectory, what);
	return what;
}

void WebProcess::setAdFilterListInBackground(const String& path, Function<void(const String&)>&& done)
{
	uint32_t generation = ++m_adFilterGeneration;
	if (path.isEmpty()) {
		m_adFilter = nullptr;
		done("off"_s);
		return;
	}
	Thread::create("Ad filter"_s, [path = path.isolatedCopy(), dataDirectory = m_dataDirectory.isolatedCopy(), generation, done = WTFMove(done)]() mutable {
		// Last on its core, after the paint worker and the network threads there: the parse is seconds
		// of nothing but CPU.
		OSSetThreadPriority(OSGetCurrentThread(), 28);
		auto start = MonotonicTime::now();
		String what;
		auto adFilter = loadAdFilter(path, dataDirectory, what);
		what = makeString(what, ", "_s, static_cast<int64_t>((MonotonicTime::now() - start).milliseconds()), " ms on core "_s, OSGetCoreId());
		callOnMainThread([adFilter = WTFMove(adFilter), what = what.isolatedCopy(), generation, done = WTFMove(done)]() mutable {
			auto& process = WebProcess::singleton();
			if (process.m_terminating)
				return;
			if (generation != process.m_adFilterGeneration) {
				done(makeString("dropped for a newer list: "_s, what));
				return;
			}
			process.m_adFilter = WTFMove(adFilter);
			done(what);
		});
	})->detach();
}

WebCore::NetworkStorageSession* WebProcess::storageSession(PAL::SessionID) const
{
    return &NetworkStorageSessionMap::defaultStorageSession();
}

} // namespace WebKit

RefPtr<WebCore::SharedBuffer> loadResourceIntoBuffer(const char* name);
RefPtr<WebCore::SharedBuffer> loadResourceIntoBuffer(const char* name)
{
	auto it = WebKit::resourceImages().find(String::fromLatin1(name));
	if (it == WebKit::resourceImages().end())
		return nullptr;
	return WebCore::SharedBuffer::create(it->value.span());
}

