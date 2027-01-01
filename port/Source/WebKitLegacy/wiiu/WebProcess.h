#pragma once

#include <functional>
#include <memory>
#include <wtf/Function.h>
#include <wtf/HashMap.h>
#include <WebCore/PageIdentifier.h>
#include <WebCore/FrameIdentifier.h>
#include <pal/SessionID.h>
#include "CacheModel.h"
#include <WebCore/NetworkingContext.h>
#include "NetworkSession.h"
#include "StorageQuota.h"
#include <wtf/HashCountedSet.h>
#include "ABPFilterParser.h"


namespace WebCore {
	class DocumentLoader;
	class CacheStorageProvider;
    class SWServer;
    class LocalWebLockRegistry;
};

namespace WebKit {

class WebFrame;
class WebPage;
class WebSWOriginStore;
class WebSWServerConnection;
class WebSWServerToContextConnection;
class ServiceWorkerFetchTask;
class CacheStorageEngineConnection;

class WebPageCreationParameters
{
public:
	WebPageCreationParameters() {};
	~WebPageCreationParameters() {};
};

class WebProcess
{
public:
    static WebProcess& singleton();

	// dataDirectory holds what the engine writes (caches, web storage); resourceDirectory holds
	// what it only reads, like the images WebCore asks for by name. sharedDataDirectory is the app's
	// data root for the account inventory.
	void initialize(const String& dataDirectory, const String& resourceDirectory, const String& sharedDataDirectory);
	// step runs each part of the shutdown, told what it's doing and what it did, for a log.
	void terminate(const std::function<void(const char* doing, const char* done, const std::function<void()>& work)>& step);
	void waitForThreads();

    WebPage* webPage(WebCore::PageIdentifier) const;
    void createWebPage(WebCore::PageIdentifier, WebPageCreationParameters&&);
    void removeWebPage(WebCore::PageIdentifier);
    WebPage* focusedWebPage() const;

    WebFrame* webFrame(WebCore::FrameIdentifier) const;
    void addWebFrame(WebCore::FrameIdentifier, WebFrame*);
    void removeWebFrame(WebCore::FrameIdentifier);
    size_t webFrameCount() const { return m_frameMap.size(); }

	WebPage* webPageForHost(const WTF::String &host);

	PAL::SessionID sessionID() const { ASSERT(m_sessionID); return *m_sessionID; }
	RefPtr<WebCore::NetworkingContext> networkingContext() { return m_dummyNetworkingContext; }

#if HAS_CACHE_STORAGE
	WebCore::CacheStorageProvider& cacheStorageProvider() { return m_cacheStorageProvider.get(); }
    CacheStorageEngineConnection& cacheStorageEngineConnection() { return *m_cacheStorageEngineConnection.get(); }
#endif
    NetworkSession& networkSession() { return *m_networkSession.get(); }

    // those two are to simplify NetworkCache stuff
    NetworkSession* networkSession(PAL::SessionID) { return &networkSession(); }
    WebCore::NetworkStorageSession* storageSession(PAL::SessionID) const;

	void setCacheModel(WebKit::CacheModel cacheModel);
	WebKit::CacheModel cacheModel() const { return m_cacheModel; }
	
	void setDiskCacheSize(int64_t sizeMax);
	int64_t diskCacheSize() const { return m_diskCacheSize; }
	int64_t maxDiskCacheSize() const;
 
    void setCookieJarPath(const String& path);
    // A style sheet under every page's own, by URL, for the pages there are and the ones to come.
    void setUserStyleSheet(const String& url);
    // A bare video or sound file opens as a page with a media element that loads it, instead of
    // going to the download question. On while the app plays media elements.
    void setMediaDocuments(bool on) { m_mediaDocuments = on; }
    bool mediaDocuments() const { return m_mediaDocuments; }

	void dumpWebCoreStatistics();
	
	void garbageCollectJavaScriptObjects();

	void clearResourceCaches();
	
	// Runs whatever the main run loop has due. The app calls it every frame.
	void iterate();
	
	// Whether the ad filter lets url through for a page on mainPageHost. A page with ad blocking off
	// gets everything.
	bool shouldAllowRequest(const char *url, const char *mainPageHost, WebCore::DocumentLoader& loader);
	// Reads an Adblock Plus filter list for shouldAllowRequest, or takes what was made of the same
	// list last time from the data folder. A .dat path is a list this parser serialized, which loads
	// as it is. An empty path turns the filter off. Returns what it did, for a log.
	String setAdFilterList(const String& path);
	// The same on a thread of its own, since a list the size of EasyList takes seconds to parse. The
	// filter in use stays until the new one is ready, then done gets what was done, on this thread. A
	// later call of either wins over one still working, and done isn't called once terminate starts.
	void setAdFilterListInBackground(const String& path, Function<void(const String&)>&& done);
	
	void returnedFromConstrainedRunLoop();
	void dispatchAllEvents();
 
    const String& dataDirectory() const { return m_dataDirectory; }
    const String& resourceDirectory() const { return m_resourceDirectory; }
    uint64_t storageBudgetBytes() const { return m_storageBudgetBytes; }
    const std::shared_ptr<Biscotti::StorageQuota::OriginQuota>& indexedDBQuota() const { return m_indexedDBQuota; }
    
    uint32_t blockedRequests() { return m_blockedRequests.load(); }

    Ref<WebCore::LocalWebLockRegistry> getOrCreateWebLockRegistry(bool isPrivateBrowsingEnabled);

protected:
    HashMap<WebCore::FrameIdentifier, WebFrame*> m_frameMap;
    HashMap<WebCore::PageIdentifier, RefPtr<WebPage>> m_pageMap;

	WebProcess();
	~WebProcess();

    bool m_hasSetCacheModel { false };
    CacheModel m_cacheModel { CacheModel::DocumentViewer };
    static const int64_t ms_diskCacheSizeUninitialized = 0x7FFFFFFFFFFFFFFFll;
    int64_t m_diskCacheSize { ms_diskCacheSizeUninitialized };
    std::optional<PAL::SessionID> m_sessionID;
#if HAS_CACHE_STORAGE
    Ref<WebCore::CacheStorageProvider> m_cacheStorageProvider;
    RefPtr<CacheStorageEngineConnection> m_cacheStorageEngineConnection;
#endif

    RefPtr<WebCore::NetworkingContext> m_dummyNetworkingContext;

    std::unique_ptr<NetworkSession> m_networkSession;
    std::atomic<uint32_t> m_blockedRequests;
    // The ad filter, null while it's off.
    struct AdFilter {
        // What filter was read from when it came from the cache, since it keeps pointers into it.
        Vector<char> data;
        ABP::ABPFilterParser filter;
    };
    static std::unique_ptr<AdFilter> loadAdFilter(const String& path, const String& dataDirectory, String& what);
    std::unique_ptr<AdFilter> m_adFilter;
    // Counts setAdFilterList calls, so a list that finishes after a newer call is dropped.
    uint32_t m_adFilterGeneration { 0 };
    bool m_terminating { false };
	
    String m_dataDirectory;
    uint64_t m_storageBudgetBytes { 64 * 1024 * 1024 };
    std::shared_ptr<Biscotti::StorageQuota::OriginQuota> m_indexedDBQuota;
    String m_resourceDirectory;
    String m_userStyleSheet;
    bool m_mediaDocuments { false };
};

}
