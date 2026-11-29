// The network calls in BiscottiNet.h.

#include "BiscottiNet.h"

#include "CurlFetcher.h"
#include "../port/Source/WebCore/platform/wiiu/SocketSetupWiiU.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <unistd.h>

#ifdef __WIIU__
#include "BiscottiLog.h"
#include <nn/ac/ac_c.h>
#endif

namespace Biscotti::Net {

namespace {

std::mutex stateLock;
std::function<Link()> linkSource;
std::function<void(const std::string&)> logSink;
// -1 until the first call reads NET_TUNE, then 0 or 1.
int tuningState = -1;
// How the last socket line went, without its prefix, so tuneSocket() and get() don't each log it again
// for the other.
std::string lastSocketState;

void emit(const std::string& line)
{
    std::function<void(const std::string&)> sink;
    {
        std::lock_guard<std::mutex> locker(stateLock);
        sink = logSink;
    }
    if (sink)
        sink(line);
    else {
#ifdef __WIIU__
        Biscotti::Log::info("%s", line.c_str());
#else
        fprintf(stderr, "%s\n", line.c_str());
#endif
    }
}

double milliseconds()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Whether state differs from the last one logged, which it becomes.
bool socketStateChanged(const std::string& state)
{
    std::lock_guard<std::mutex> locker(stateLock);
    bool changed = state != lastSocketState;
    lastSocketState = state;
    return changed;
}

Link systemLink()
{
    auto platform = Discovery::systemPlatform();
    auto network = platform->network();
    return { network.up, network.address };
}

} // namespace

Link link()
{
    std::function<Link()> source;
    {
        std::lock_guard<std::mutex> locker(stateLock);
        source = linkSource;
    }
    return source ? source() : systemLink();
}

std::string formatAddress(uint32_t address)
{
    return Discovery::formatAddress(address);
}

void setLinkSource(std::function<Link()> source)
{
    std::lock_guard<std::mutex> locker(stateLock);
    linkSource = std::move(source);
}

void setLog(std::function<void(const std::string&)> sink)
{
    std::lock_guard<std::mutex> locker(stateLock);
    logSink = std::move(sink);
}

bool waitUp(unsigned timeoutMs, unsigned* elapsedMs)
{
    double began = milliseconds();
    auto elapsed = [&] { return static_cast<unsigned>(milliseconds() - began); };
    Link now = link();
#ifdef __WIIU__
    // wut starts the connection as the app starts and doesn't wait for it. Asking again while it's
    // connecting does no harm. A test's link source has nothing to connect.
    bool system;
    {
        std::lock_guard<std::mutex> locker(stateLock);
        system = !linkSource;
    }
    if (!now.up && system)
        ACConnectAsync();
#endif
    while (!now.up && elapsed() < timeoutMs) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        now = link();
    }
    if (elapsedMs)
        *elapsedMs = elapsed();
    if (now.up)
        emit("net: link up in " + std::to_string(elapsed()) + " ms, " + formatAddress(now.address));
    else
        emit("net: link still down after " + std::to_string(elapsed()) + " ms");
    return now.up;
}

bool tuning()
{
    std::lock_guard<std::mutex> locker(stateLock);
    if (tuningState < 0) {
        const char* value = getenv("NET_TUNE");
        tuningState = value && value[0] == '0' ? 0 : 1;
    }
    return tuningState;
}

void setTuning(bool on)
{
    std::lock_guard<std::mutex> locker(stateLock);
    tuningState = on ? 1 : 0;
}

int tuneSocket(int fd, std::string* said)
{
    bool on = tuning();
    std::string how;
    // Below 0 asks for the player's setup, and 0 leaves the system's buffer.
    int got = SocketSetup::setUpPlayerSocket(fd, on ? -1 : 0, &how);
    if (said)
        *said = how;
    std::string state = std::string("tuning ") + (on ? "on" : "off") + ", " + how + ", receive buffer " + std::to_string(got);
    if (socketStateChanged(state))
        emit("net: socket " + state);
    return got;
}

int closeSocket(int fd)
{
#ifdef __WIIU__
    return SocketSetup::close(fd);
#else
    // The count is the console's.
    return ::close(fd);
#endif
}

int openSockets()
{
    return SocketSetup::openCount().load();
}

namespace {

// How long a thread's idle connection stays before the next get starts over. A server closes an
// idle one sooner than this, and the socket count is the console's, about 32 a process.
constexpr auto idleKeep = std::chrono::seconds(30);

// One handle per calling thread, so repeat GETs to a host reuse its connection. A thread holds at
// most one idle connection (the handle keeps one). busy is set while a GET runs on it.
struct ThreadFetcher {
    std::unique_ptr<::Media::CurlFetcher> fetcher;
    std::chrono::steady_clock::time_point last;
    bool busy { false };
};

#ifdef __WIIU__
// The console's link has no thread_local (elf2rpl refuses its relocations), so the handles sit in
// a table keyed by thread id, and a call drops the other threads' handles that have been idle past
// idleKeep. A thread that ended doesn't hold its socket longer than that.
std::mutex& fetcherTableLock()
{
    static std::mutex lock;
    return lock;
}

// Null when this thread's handle is already running a GET, for a GET made from its callbacks.
ThreadFetcher* threadFetcher()
{
    static std::map<std::thread::id, ThreadFetcher> table;
    std::lock_guard<std::mutex> hold(fetcherTableLock());
    auto now = std::chrono::steady_clock::now();
    for (auto it = table.begin(); it != table.end();) {
        if (it->first != std::this_thread::get_id() && !it->second.busy && now - it->second.last > idleKeep)
            it = table.erase(it);
        else
            ++it;
    }
    ThreadFetcher& mine = table[std::this_thread::get_id()];
    if (mine.busy)
        return nullptr;
    mine.busy = true;
    return &mine;
}

void releaseThreadFetcher(ThreadFetcher& mine)
{
    std::lock_guard<std::mutex> hold(fetcherTableLock());
    mine.last = std::chrono::steady_clock::now();
    mine.busy = false;
}
#else
// A thread's handle closes its socket when the thread ends. Null when it's already running a GET.
ThreadFetcher* threadFetcher()
{
    thread_local ThreadFetcher own;
    if (own.busy)
        return nullptr;
    own.busy = true;
    return &own;
}

void releaseThreadFetcher(ThreadFetcher& mine)
{
    mine.last = std::chrono::steady_clock::now();
    mine.busy = false;
}
#endif

} // namespace

GetResult get(const std::string& url, const GetOptions& options, const std::atomic<bool>& cancel)
{
    ::Media::CurlFetcher::Options curl;
    curl.caFile = options.caFile;
    curl.proxy = options.proxy;
    curl.userAgent = options.userAgent;
    curl.connectSeconds = options.connectSeconds;
    curl.stallSeconds = options.stallSeconds;
    curl.totalSeconds = options.timeoutSeconds;
    curl.maxBody = options.maxBody;
    curl.headers = options.headers;
    curl.onHeader = options.onHeader;
    curl.receiveBuffer = tuning() ? -1 : 0;
    curl.maxIdleConnections = 1;
    curl.pool = true;

    GetResult result;
    uint64_t bytes = 0;
    auto take = options.onBody;
    // Counts the bytes either way: with no onBody the fetcher keeps them in the response.
    if (take) {
        curl.onBody = [&bytes, take](const uint8_t* data, size_t size) {
            bytes += size;
            return take(data, size);
        };
    }
    // A GET from inside another's callbacks on this thread gets a handle of its own for the call,
    // since the thread's handle is still running the outer transfer.
    ThreadFetcher* mine = threadFetcher();
    std::unique_ptr<::Media::CurlFetcher> nested;
    ::Media::CurlFetcher* fetcher;
    if (mine) {
        auto now = std::chrono::steady_clock::now();
        if (mine->fetcher && now - mine->last > idleKeep)
            mine->fetcher.reset();
        if (mine->fetcher)
            mine->fetcher->setOptions(std::move(curl));
        else
            mine->fetcher = std::make_unique<::Media::CurlFetcher>(std::move(curl));
        fetcher = mine->fetcher.get();
    } else {
        nested = std::make_unique<::Media::CurlFetcher>(std::move(curl));
        fetcher = nested.get();
    }
    ::Media::Response response = fetcher->get(url, cancel);
    if (mine) {
        // The callbacks point into this call's frame, so they go before it returns.
        ::Media::CurlFetcher::Options spent;
        mine->fetcher->setOptions(std::move(spent));
        releaseThreadFetcher(*mine);
    }
    // A stopped or failed request closes its connection in curl, so the handle starts clean.
    result.newConnection = response.newConnection;
    result.proxy = response.proxy;
    result.status = response.status;
    result.error = response.error;
    result.cancelled = cancel.load();
    if (!take) {
        bytes = response.body.size();
        result.body = std::move(response.body);
    }
    result.bytes = bytes;
    result.connectMs = response.connect * 1000;
    result.tlsMs = response.tls * 1000;
    result.firstByteMs = response.firstByte * 1000;
    result.totalMs = response.total * 1000;
    result.receiveBuffer = response.receiveBuffer;
    result.socketOptions = response.socketOptions;
    if (response.newConnection) {
        std::string state = std::string("tuning ") + (tuning() ? "on" : "off") + ", " + response.socketOptions
            + ", receive buffer " + std::to_string(response.receiveBuffer);
        if (socketStateChanged(state))
            emit("net: get socket " + state);
    }
    return result;
}

DiscoverResult discover(const Discovery::Request& request, const std::atomic<bool>& cancel, Discovery::Platform* platform)
{
    DiscoverResult result;
    std::unique_ptr<Discovery::Platform> own;
    if (!platform) {
        own = Discovery::systemPlatform();
        platform = own.get();
    }
    Discovery::Limits limits;
    // Discovery's per-page ceilings don't apply to an app's own run, only the range of the timeout.
    Discovery::Request clamped = Discovery::clamped(request, limits);
    Discovery::run(clamped, limits, *platform, cancel, [&](Discovery::Event&& event) {
        if (event.type == Discovery::Event::Type::Answer)
            result.found.push_back({ event.address, event.port, event.data, event.elapsedMs });
        else if (event.type == Discovery::Event::Type::Error && result.found.empty())
            result.error = Discovery::errorName(event.error);
    }, [](const std::string& line) { emit("net: discover " + line); });
    return result;
}

} // namespace Biscotti::Net
