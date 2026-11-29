// The fetcher in CurlFetcher.h.

#include "CurlFetcher.h"

#include "ConsoleProxy.h"
#include "RedirectHeaders.h"
#include "../port/Source/WebCore/platform/wiiu/SocketSetupWiiU.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <curl/curl.h>
#include <mutex>
#include <sys/ioctl.h>
#include <sys/socket.h>

#ifdef __WIIU__
#include "../port/Source/WebKitLegacy/wiiu/BiscottiLog.h"
#endif

namespace Media {

namespace {

// Past this, a Content-Length is taken for a mistake and the body grows as it comes.
constexpr curl_off_t kLargestBody = 64 * 1024 * 1024;

struct Body {
    CURL* curl;
    std::vector<uint8_t>* bytes;
    bool sample;
    size_t maxBody;
    const std::function<bool(const uint8_t*, size_t)>* onBody;
    // The bytes that came in, which a streaming body callback doesn't leave in the vector.
    size_t received { 0 };
    bool over { false };
    bool refused { false };
    int samples { 0 };
    long long queuedTotal { 0 };
    int queuedMost { 0 };
};

// The first bytes set the whole body aside when the answer says how long it is, so a segment takes
// one block of the heap rather than one after another as it grows.
size_t collect(char* data, size_t size, size_t count, void* sink)
{
    auto* body = static_cast<Body*>(sink);
    // Returning less than came in makes curl give up the transfer.
    if (body->maxBody && body->received + size * count > body->maxBody) {
        body->over = true;
        return 0;
    }
    body->received += size * count;
    if (body->onBody && *body->onBody) {
        if (!(*body->onBody)(reinterpret_cast<const uint8_t*>(data), size * count)) {
            body->refused = true;
            return 0;
        }
        return size * count;
    }
    if (body->bytes->empty()) {
        curl_off_t length = -1;
        curl_easy_getinfo(body->curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &length);
        if (body->maxBody && length > 0 && static_cast<curl_off_t>(body->maxBody) < length) {
            body->over = true;
            return 0;
        }
        if (length > 0 && length <= kLargestBody)
            body->bytes->reserve(static_cast<size_t>(length));
    }
    curl_socket_t socket = CURL_SOCKET_BAD;
    int queued = 0;
    if (body->sample && curl_easy_getinfo(body->curl, CURLINFO_ACTIVESOCKET, &socket) == CURLE_OK
        && socket != CURL_SOCKET_BAD && !ioctl(socket, FIONREAD, &queued)) {
        ++body->samples;
        body->queuedTotal += queued;
        body->queuedMost = std::max(body->queuedMost, queued);
    }
    body->bytes->insert(body->bytes->end(), data, data + size * count);
    return size * count;
}

// What the header callback works from: the caller's own sink, and the redirect rule's state.
struct HeaderSink {
    const std::function<void(const std::string&)>* callback { nullptr };
    CURL* curl { nullptr };
    const std::vector<std::string>* lines { nullptr };
    curl_slist* trimmed { nullptr };
    std::string first;
    std::string current;
    std::string leftTo;
    bool left { false };
    bool watching { false };
};

// A header line comes in on its own; a new status line means a redirect started a new answer. A
// Location that leaves the request's origin swaps the list curl sends for the plain headers alone,
// before curl builds the next request.
size_t collectHeader(char* data, size_t size, size_t count, void* sink)
{
    auto* state = static_cast<HeaderSink*>(sink);
    size_t length = size * count;
    size_t end = length;
    while (end && (data[end - 1] == '\r' || data[end - 1] == '\n'))
        --end;
    if (end && state->watching) {
        std::string value;
        if (RedirectHeaders::locationValue(std::string(data, end), value)) {
            state->current = RedirectHeaders::nextOrigin(state->current, value);
            if (!state->left && state->current != state->first) {
                state->left = true;
                state->leftTo = state->current;
                for (auto& kept : RedirectHeaders::forOtherOrigin(*state->lines))
                    state->trimmed = curl_slist_append(state->trimmed, kept.c_str());
                curl_easy_setopt(state->curl, CURLOPT_HTTPHEADER, state->trimmed);
            }
        }
    }
    if (end && state->callback && *state->callback)
        (*state->callback)(std::string(data, end));
    return length;
}

// Returning nonzero makes curl give up, which is how stop gets in.
int progress(void* stop, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return static_cast<const std::atomic<bool>*>(stop)->load() ? 1 : 0;
}

struct Setup {
    int receiveBuffer;
    std::string* said;
    // The receive buffer the setup read back from the newest socket, -1 or 0 when it couldn't.
    int got { 0 };
};

// Each new socket, before it connects, set up the way SocketSetupWiiU.h says.
int setUpSocket(void* context, curl_socket_t socket, curlsocktype)
{
    auto* setup = static_cast<Setup*>(context);
    setup->got = SocketSetup::setUpPlayerSocket(socket, setup->receiveBuffer, setup->said);
    return CURL_SOCKOPT_OK;
}

#ifdef __WIIU__
// Every socket setUpSocket counted comes back through here.
int closeSocket(void*, curl_socket_t socket)
{
    return SocketSetup::close(socket);
}
#endif

std::mutex noteLock;
std::function<void(const std::string&)> noteSink;

void note(const std::string& line)
{
    std::function<void(const std::string&)> sink;
    {
        std::lock_guard<std::mutex> locker(noteLock);
        sink = noteSink;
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

// An env.txt switch that's on unless it's 0, read once.
bool switchOn(const char* name, std::atomic<int>& state)
{
    int value = state.load();
    if (value < 0) {
        const char* text = getenv(name);
        value = text && text[0] == '0' ? 0 : 1;
        state = value;
    }
    return value;
}

std::atomic<int> poolState { -1 };
std::atomic<int> proxyState { -1 };
std::atomic<int> redirectState { -1 };

// The idle connections a pooled handle keeps, enough for TwitchU's six emote fetches to one host.
// The console gives a process about 32 sockets.
constexpr long kPoolConnections = 6;

// What the pooled fetchers share: curl's TLS session cache, behind one lock. Connections stay with
// each handle, since curl doesn't support a connection cache shared by threads running at once.
class Pool {
public:
    static Pool& instance()
    {
        static Pool pool;
        return pool;
    }

    CURLSH* share() const { return m_share; }

private:
    Pool()
    {
        m_share = curl_share_init();
        if (!m_share)
            return;
        curl_share_setopt(m_share, CURLSHOPT_LOCKFUNC, lockData);
        curl_share_setopt(m_share, CURLSHOPT_UNLOCKFUNC, unlockData);
        curl_share_setopt(m_share, CURLSHOPT_USERDATA, this);
        curl_share_setopt(m_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
    }

    static void lockData(CURL*, curl_lock_data data, curl_lock_access, void* user)
    {
        static_cast<Pool*>(user)->m_locks[data].lock();
    }

    static void unlockData(CURL*, curl_lock_data data, void* user)
    {
        static_cast<Pool*>(user)->m_locks[data].unlock();
    }

    CURLSH* m_share { nullptr };
    std::recursive_mutex m_locks[CURL_LOCK_DATA_LAST];
};

// Addresses that stay off the console's proxy: this machine and the local network, where a proxy
// has no route.
constexpr const char* kNoProxy = "localhost,127.0.0.0/8,10.0.0.0/8,172.16.0.0/12,192.168.0.0/16,169.254.0.0/16,.local";

bool inNet(unsigned long address, unsigned long base, int bits)
{
    unsigned long mask = bits ? (0xffffffffUL << (32 - bits)) & 0xffffffffUL : 0;
    return (address & mask) == base;
}

// The smaller of two limits where 0 is none.
template<typename T> T tighter(T one, T other)
{
    return !one || (other && other < one) ? other : one;
}

double seconds(CURL* curl, CURLINFO info)
{
    curl_off_t microseconds = 0;
    curl_easy_getinfo(curl, info, &microseconds);
    return static_cast<double>(microseconds) / 1e6;
}

} // namespace

CurlFetcher::CurlFetcher(Options options)
    : m_options(std::move(options))
{
}

CurlFetcher::~CurlFetcher()
{
    if (m_handle)
        curl_easy_cleanup(static_cast<CURL*>(m_handle));
}

void CurlFetcher::setLog(std::function<void(const std::string&)> sink)
{
    std::lock_guard<std::mutex> locker(noteLock);
    noteSink = std::move(sink);
}

bool CurlFetcher::poolEnabled()
{
    return switchOn("NET_POOL", poolState);
}

void CurlFetcher::setPoolEnabled(bool on)
{
    poolState = on ? 1 : 0;
}

bool CurlFetcher::consoleProxyEnabled()
{
    return switchOn("NET_PROXY", proxyState);
}

void CurlFetcher::setConsoleProxyEnabled(bool on)
{
    proxyState = on ? 1 : 0;
}

namespace {

struct AppProxy {
    std::mutex lock;
    std::string url;
    bool console { true };
};

AppProxy& appProxy()
{
    static AppProxy instance;
    return instance;
}

} // namespace

void CurlFetcher::setAppProxy(const std::string& url, bool console)
{
    auto& proxy = appProxy();
    std::lock_guard<std::mutex> hold(proxy.lock);
    proxy.url = url;
    proxy.console = console;
}

std::string CurlFetcher::requestProxy(const std::string& own, bool consoleProxy, const char*& noProxy)
{
    noProxy = nullptr;
    if (!own.empty() || !consoleProxy)
        return own;
    {
        auto& proxy = appProxy();
        std::lock_guard<std::mutex> hold(proxy.lock);
        if (!proxy.url.empty())
            return proxy.url;
        if (!proxy.console)
            return { };
    }
    if (!consoleProxyEnabled())
        return { };
    std::string url = Biscotti::Net::consoleProxy().url();
    if (!url.empty())
        noProxy = kNoProxy;
    return url;
}

bool CurlFetcher::redirectHeadersTrimmed()
{
    return switchOn("NET_REDIRECT_HEADERS", redirectState);
}

void CurlFetcher::setRedirectHeadersTrimmed(bool on)
{
    redirectState = on ? 1 : 0;
}

bool CurlFetcher::keepsOffProxy(const std::string& url)
{
    size_t scheme = url.find("://");
    if (scheme == std::string::npos)
        return false;
    size_t begin = scheme + 3;
    size_t end = url.find_first_of("/?#", begin);
    std::string host = url.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
    size_t at = host.rfind('@');
    if (at != std::string::npos)
        host.erase(0, at + 1);
    // The no-proxy list has no IPv6 entries, so a bracketed address goes through the proxy.
    if (!host.empty() && host[0] == '[')
        return false;
    size_t colon = host.find(':');
    if (colon != std::string::npos)
        host.erase(colon);
    for (char& c : host)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    while (!host.empty() && host.back() == '.')
        host.pop_back();
    if (host == "localhost" || (host.size() > 6 && host.compare(host.size() - 6, 6, ".local") == 0))
        return true;
    unsigned a = 0, b = 0, c = 0, d = 0;
    char tail = 0;
    if (std::sscanf(host.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4 || a > 255 || b > 255 || c > 255 || d > 255)
        return false;
    unsigned long address = (static_cast<unsigned long>(a) << 24) | (b << 16) | (c << 8) | d;
    return inNet(address, 0x7f000000UL, 8) || inNet(address, 0x0a000000UL, 8) || inNet(address, 0xac100000UL, 12)
        || inNet(address, 0xc0a80000UL, 16) || inNet(address, 0xa9fe0000UL, 16);
}

Response CurlFetcher::get(const std::string& url, const std::atomic<bool>& stop)
{
    return fetch(url, nullptr, stop);
}

Response CurlFetcher::getRange(const std::string& url, uint64_t offset, uint64_t length, const std::atomic<bool>& stop)
{
    return getRangeLimited(url, offset, length, { }, stop);
}

Response CurlFetcher::getLimited(const std::string& url, const Limits& limits, const std::atomic<bool>& stop)
{
    return fetch(url, nullptr, stop, nullptr, limits);
}

Response CurlFetcher::getRangeLimited(const std::string& url, uint64_t offset, uint64_t length, const Limits& limits,
    const std::atomic<bool>& stop)
{
    std::string range = std::to_string(offset) + "-" + (length ? std::to_string(offset + length - 1) : std::string());
    Response response = fetch(url, range.c_str(), stop, nullptr, limits);
    cutRange(response, offset, length);
    return response;
}

Response CurlFetcher::post(const std::string& url, const std::string& body, const std::atomic<bool>& stop)
{
    return fetch(url, nullptr, stop, &body);
}

Response CurlFetcher::fetch(const std::string& url, const char* range, const std::atomic<bool>& stop, const std::string* post,
    const Limits& limits)
{
    Response response;
    // Made on the first request, so curl's global setup waits for whoever sets up the network.
    if (!m_handle)
        m_handle = curl_easy_init();
    auto* curl = static_cast<CURL*>(m_handle);
    if (!curl) {
        response.error = "no curl handle";
        return response;
    }
    char message[CURL_ERROR_SIZE] = { };
    curl_easy_reset(curl);
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    if (range)
        curl_easy_setopt(curl, CURLOPT_RANGE, range);
    if (post) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post->data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(post->size()));
    }
    // A curl with nghttp2 picks HTTP/2 for HTTPS by itself, and the player's fetches stay on 1.1.
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    bool pooled = m_options.pool && poolEnabled();
    Pool* pool = pooled ? &Pool::instance() : nullptr;
    if (pool && pool->share()) {
        curl_easy_setopt(curl, CURLOPT_SHARE, pool->share());
        curl_easy_setopt(curl, CURLOPT_MAXCONNECTS, kPoolConnections);
    } else {
        pooled = false;
        if (m_options.maxIdleConnections > 0)
            curl_easy_setopt(curl, CURLOPT_MAXCONNECTS, m_options.maxIdleConnections);
    }
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, m_options.connectSeconds);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, m_options.stallSeconds);
    if (m_options.rateLimit > 0)
        curl_easy_setopt(curl, CURLOPT_MAX_RECV_SPEED_LARGE, static_cast<curl_off_t>(m_options.rateLimit / 8));
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, message);
    long totalSeconds = tighter(m_options.totalSeconds, limits.totalSeconds);
    if (totalSeconds > 0)
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, totalSeconds);
    Body body { curl, &response.body, m_options.sampleQueue, tighter(m_options.maxBody, limits.maxBody), &m_options.onBody };
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, const_cast<std::atomic<bool>*>(&stop));
    curl_slist* headers = nullptr;
    for (auto& line : m_options.headers)
        headers = curl_slist_append(headers, line.c_str());
    if (headers)
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    HeaderSink sink;
    sink.callback = &m_options.onHeader;
    sink.curl = curl;
    sink.lines = &m_options.headers;
    sink.first = RedirectHeaders::originOf(url);
    sink.current = sink.first;
    sink.watching = headers && !sink.first.empty() && redirectHeadersTrimmed();
    if (m_options.onHeader || sink.watching) {
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, collectHeader);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &sink);
    }
    if (!m_options.caFile.empty())
        curl_easy_setopt(curl, CURLOPT_CAINFO, m_options.caFile.c_str());
    const char* noProxy = nullptr;
    std::string proxy = requestProxy(m_options.proxy, m_options.consoleProxy, noProxy);
    bool console = noProxy != nullptr;
    if (!proxy.empty()) {
        curl_easy_setopt(curl, CURLOPT_PROXY, proxy.c_str());
        if (noProxy)
            curl_easy_setopt(curl, CURLOPT_NOPROXY, noProxy);
    }
    if (console) {
        static std::once_flag said;
        std::call_once(said, [&] { note("net: console proxy " + proxy + " applied to fetches that set none"); });
    } else if (!proxy.empty() && m_options.proxy.empty()) {
        // The app's URL can hold its password, so the line leaves it out.
        static std::once_flag said;
        std::call_once(said, [&] { note("net: the app's proxy applied to fetches that set none"); });
    }
    if (!m_options.userAgent.empty())
        curl_easy_setopt(curl, CURLOPT_USERAGENT, m_options.userAgent.c_str());
    Setup setup { m_options.receiveBuffer, &response.socketOptions };
    curl_easy_setopt(curl, CURLOPT_SOCKOPTFUNCTION, setUpSocket);
    curl_easy_setopt(curl, CURLOPT_SOCKOPTDATA, &setup);
#ifdef __WIIU__
    curl_easy_setopt(curl, CURLOPT_CLOSESOCKETFUNCTION, closeSocket);
#endif

    if (pooled) {
        static std::once_flag said;
        std::call_once(said, [] { note("net: pool on, fetchers share TLS sessions"); });
    }
    CURLcode result = curl_easy_perform(curl);
    // The handle is reset for the next request, so the list goes now.
    curl_slist_free_all(headers);
    curl_slist_free_all(sink.trimmed);
    if (sink.left)
        note("net: redirect from " + sink.first + " to " + sink.leftTo + " dropped the request's headers but the plain ones");
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    // A file:// URL has no HTTP status, so one read whole counts as 200.
    response.status = result == CURLE_OK && !status ? 200 : static_cast<int>(status);
    if (console) {
        // A request to an address the proxy is kept off went direct.
        if (!keepsOffProxy(url))
            response.proxy = proxy;
    }
    char* effective = nullptr;
    if (curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK && effective && url != effective)
        response.url = effective;
    long connects = 0;
    curl_easy_getinfo(curl, CURLINFO_NUM_CONNECTS, &connects);
    response.newConnection = connects > 0;
    response.connect = seconds(curl, CURLINFO_CONNECT_TIME_T);
    response.tls = seconds(curl, CURLINFO_APPCONNECT_TIME_T);
    response.firstByte = seconds(curl, CURLINFO_STARTTRANSFER_TIME_T);
    response.total = seconds(curl, CURLINFO_TOTAL_TIME_T);
    // The window a connection gets is its socket's receive buffer, whatever was asked for.
    curl_socket_t socket = CURL_SOCKET_BAD;
    if (response.newConnection && curl_easy_getinfo(curl, CURLINFO_ACTIVESOCKET, &socket) == CURLE_OK
        && socket != CURL_SOCKET_BAD) {
        int value = 0;
        socklen_t length = sizeof(value);
        if (!getsockopt(socket, SOL_SOCKET, SO_RCVBUF, &value, &length))
            response.receiveBuffer = value;
    }
    // A server that closes after its answer leaves no socket to ask, so the setup's own read-back stands in.
    if (response.newConnection && !response.receiveBuffer && setup.got > 0)
        response.receiveBuffer = setup.got;
    if (body.samples) {
        response.queuedMost = body.queuedMost;
        response.queuedAverage = static_cast<int>(body.queuedTotal / body.samples);
    }
    if (result != CURLE_OK) {
        response.complete = false;
        response.overLimit = body.over;
        response.error = body.refused ? "stopped by the body callback" : body.over ? "body over the limit" : message[0] ? message : curl_easy_strerror(result);
        // A body cut short by the limit or the clock isn't a body.
        if ((result != CURLE_HTTP_RETURNED_ERROR && !response.status) || body.over || result == CURLE_OPERATION_TIMEDOUT)
            response.body.clear();
    }
    return response;
}

} // namespace Media
