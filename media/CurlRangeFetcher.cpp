// The fetcher in CurlRangeFetcher.h.

#include "CurlRangeFetcher.h"

#include "../port/Source/WebCore/platform/wiiu/SocketSetupWiiU.h"
#include "RedirectHeaders.h"

#include <curl/curl.h>
#include <strings.h>
#include <sys/socket.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace Media {

namespace {

// How much of an answer that isn't the file gets kept, for an error code in it.
constexpr size_t kBodyKept = 4096;

struct Transfer {
    CURL* curl;
    RangeResponse* response;
    std::atomic<int64_t>* received;
    int64_t offset;
    size_t length;
    // The most of a whole file sent in place of the range that gets kept whole, 0 for none.
    size_t wholeMost { 0 };
    // The last answer's Content-Length, for a server that sent the whole file.
    int64_t contentLength { -1 };
    // Where the last answer's Content-Range starts, or -1.
    int64_t rangeStart { -1 };
    // What the body is, known at its first bytes: -1 before them, then the bytes still to skip
    // to reach offset in a whole file.
    int64_t skip { -1 };
    bool file { false };
    // body holds a whole file from its first byte, for as long as it fits wholeMost.
    bool whole { false };
    // Stopped once a whole file had given everything asked for.
    bool cut { false };
    // Stopped because the range starts after offset.
    bool misplaced { false };
    // With the options' headers and redirect trimming on: the headers, the origin asked and the
    // one the redirects reached, and the plain list once one left it.
    const std::vector<std::string>* lines { nullptr };
    std::string first { };
    std::string current { };
    curl_slist* trimmed { nullptr };
    bool left { false };
};

// A whole file kept from its first byte turns into the range asked for: what came so far is cut
// down to the range, and the rest of the answer skips on to it.
void keepRange(Transfer& transfer)
{
    auto& body = transfer.response->body;
    int64_t have = static_cast<int64_t>(body.size());
    transfer.whole = false;
    if (transfer.offset < have) {
        body.erase(body.begin(), body.begin() + transfer.offset);
        if (body.size() > transfer.length)
            body.resize(transfer.length);
        transfer.skip = 0;
    } else {
        body.clear();
        transfer.skip = transfer.offset - have;
    }
}

// Parses the number after prefix in a header line, or returns -1.
int64_t headerNumber(const std::string& line, const char* prefix, char after)
{
    size_t length = strlen(prefix);
    if (line.size() < length || strncasecmp(line.c_str(), prefix, length))
        return -1;
    size_t at = after ? line.find(after, length) : length;
    if (at == std::string::npos)
        return -1;
    at = line.find_first_not_of(" \t/", at);
    if (at == std::string::npos || line[at] < '0' || line[at] > '9')
        return -1;
    return strtoll(line.c_str() + at, nullptr, 10);
}

// Where a Content-Range line's range starts, or -1 when it has none, as a 416's */size.
int64_t rangeStart(const std::string& line)
{
    size_t at = line.find("bytes", strlen("content-range:"));
    if (at == std::string::npos)
        return -1;
    at = line.find_first_not_of(" \t", at + strlen("bytes"));
    if (at == std::string::npos || line[at] < '0' || line[at] > '9')
        return -1;
    return strtoll(line.c_str() + at, nullptr, 10);
}

// Every answer's headers come through here, a redirect's too, so a status line starts over.
size_t header(char* data, size_t size, size_t count, void* sink)
{
    auto* transfer = static_cast<Transfer*>(sink);
    std::string line(data, size * count);
    std::string location;
    if (transfer->lines && RedirectHeaders::locationValue(line, location)) {
        // A Location that leaves the request's origin sends the plain headers alone from then on.
        while (!location.empty() && (location.back() == '\r' || location.back() == '\n'))
            location.pop_back();
        transfer->current = RedirectHeaders::nextOrigin(transfer->current, location);
        if (!transfer->left && transfer->current != transfer->first) {
            transfer->left = true;
            for (auto& kept : RedirectHeaders::forOtherOrigin(*transfer->lines))
                transfer->trimmed = curl_slist_append(transfer->trimmed, kept.c_str());
            curl_easy_setopt(transfer->curl, CURLOPT_HTTPHEADER, transfer->trimmed);
        }
    }
    if (!line.compare(0, 5, "HTTP/")) {
        transfer->response->fileSize = -1;
        transfer->contentLength = -1;
        transfer->rangeStart = -1;
    } else if (int64_t total = headerNumber(line, "content-range:", '/'); total >= 0) {
        transfer->response->fileSize = total;
        transfer->rangeStart = rangeStart(line);
    } else if (int64_t length = headerNumber(line, "content-length:", 0); length >= 0)
        transfer->contentLength = length;
    return size * count;
}

size_t collect(char* data, size_t size, size_t count, void* sink)
{
    auto* transfer = static_cast<Transfer*>(sink);
    auto& body = transfer->response->body;
    size_t length = size * count;
    transfer->response->received += static_cast<int64_t>(length);
    *transfer->received += static_cast<int64_t>(length);
    if (transfer->skip < 0) {
        long status = 0;
        curl_easy_getinfo(transfer->curl, CURLINFO_RESPONSE_CODE, &status);
        // A file:// URL has no status and takes the range the way a server does.
        transfer->file = status == 200 || status == 206 || !status;
        transfer->whole = status == 200 && transfer->wholeMost
            && (transfer->contentLength < 0 || transfer->contentLength <= static_cast<int64_t>(transfer->wholeMost));
        transfer->skip = status == 200 && !transfer->whole ? transfer->offset : 0;
        // A range that starts early gets skipped up to offset, and one that starts late isn't what
        // was asked for at all.
        if (status == 206 && transfer->rangeStart >= 0) {
            if (transfer->rangeStart > transfer->offset) {
                transfer->misplaced = true;
                return 0;
            }
            transfer->skip = transfer->offset - transfer->rangeStart;
        }
        if (transfer->whole && transfer->contentLength >= 0)
            body.reserve(static_cast<size_t>(transfer->contentLength));
        else if (transfer->file && !transfer->whole)
            body.reserve(transfer->length);
    }
    if (transfer->whole) {
        if (body.size() + length <= transfer->wholeMost) {
            body.insert(body.end(), data, data + length);
            return size * count;
        }
        keepRange(*transfer);
    }
    size_t skipped = static_cast<size_t>(std::min<int64_t>(transfer->skip, static_cast<int64_t>(length)));
    transfer->skip -= static_cast<int64_t>(skipped);
    size_t limit = transfer->file ? transfer->length : kBodyKept;
    size_t take = std::min(length - skipped, limit - std::min(limit, body.size()));
    body.insert(body.end(), data + skipped, data + skipped + take);
    // More of a whole file than was asked for: the rest isn't wanted, so the transfer stops here.
    // An answer that holds just the range runs to its end, which keeps the connection for the next.
    if (transfer->file && skipped + take < length) {
        transfer->cut = true;
        return 0;
    }
    return size * count;
}

// Returning nonzero makes curl give up, which is how stop gets in.
int progress(void* stop, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return static_cast<const std::atomic<bool>*>(stop)->load() ? 1 : 0;
}

// On each new socket, before it connects, the same as CurlFetcher's.
struct Setup {
    int receiveBuffer;
    std::string* said;
};

// Each new socket, before it connects, set up the way SocketSetupWiiU.h says for a player's.
int setUpSocket(void* context, curl_socket_t socket, curlsocktype)
{
    auto* setup = static_cast<Setup*>(context);
    SocketSetup::setUpPlayerSocket(socket, setup->receiveBuffer, setup->said);
    return CURL_SOCKOPT_OK;
}

#ifdef __WIIU__
// Every socket setUpSocket counted comes back through here.
int closeSocket(void*, curl_socket_t socket)
{
    return SocketSetup::close(socket);
}
#endif

double seconds(CURL* curl, CURLINFO info)
{
    curl_off_t microseconds = 0;
    curl_easy_getinfo(curl, info, &microseconds);
    return static_cast<double>(microseconds) / 1e6;
}

} // namespace

CurlRangeFetcher::CurlRangeFetcher(CurlFetcher::Options options)
    : m_options(std::move(options))
{
}

CurlRangeFetcher::~CurlRangeFetcher()
{
    if (m_handle)
        curl_easy_cleanup(static_cast<CURL*>(m_handle));
}

RangeResponse CurlRangeFetcher::getRange(const std::string& url, int64_t offset, size_t length, const std::atomic<bool>& stop)
{
    return perform(url, offset, length, 0, stop);
}

RangeResponse CurlRangeFetcher::getRangeOrWhole(const std::string& url, int64_t offset, size_t length, size_t wholeMost, const std::atomic<bool>& stop)
{
    return perform(url, offset, length, wholeMost, stop);
}

RangeResponse CurlRangeFetcher::perform(const std::string& url, int64_t offset, size_t length, size_t wholeMost, const std::atomic<bool>& stop)
{
    RangeResponse response;
    if (offset < 0 || !length) {
        response.error = "an empty range";
        return response;
    }
    if (!m_handle)
        m_handle = curl_easy_init();
    auto* curl = static_cast<CURL*>(m_handle);
    if (!curl) {
        response.error = "no curl handle";
        return response;
    }
    char message[CURL_ERROR_SIZE] = { };
    std::string range = std::to_string(offset) + "-" + std::to_string(offset + static_cast<int64_t>(length) - 1);
    curl_easy_reset(curl);
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    // No Accept-Encoding, so the range counts the file's own bytes.
    curl_easy_setopt(curl, CURLOPT_RANGE, range.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, m_options.connectSeconds);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, m_options.stallSeconds);
    if (m_options.rateLimit > 0)
        curl_easy_setopt(curl, CURLOPT_MAX_RECV_SPEED_LARGE, static_cast<curl_off_t>(m_options.rateLimit / 8));
    if (m_options.totalSeconds > 0)
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, m_options.totalSeconds);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, message);
    Transfer transfer { curl, &response, &m_received, offset, length, wholeMost };
    curl_slist* headers = nullptr;
    for (auto& line : m_options.headers)
        headers = curl_slist_append(headers, line.c_str());
    if (headers) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        transfer.first = RedirectHeaders::originOf(url);
        transfer.current = transfer.first;
        if (!transfer.first.empty() && CurlFetcher::redirectHeadersTrimmed())
            transfer.lines = &m_options.headers;
    }
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, header);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, const_cast<std::atomic<bool>*>(&stop));
    if (!m_options.caFile.empty())
        curl_easy_setopt(curl, CURLOPT_CAINFO, m_options.caFile.c_str());
    const char* noProxy = nullptr;
    std::string proxy = CurlFetcher::requestProxy(m_options.proxy, m_options.consoleProxy, noProxy);
    if (!proxy.empty())
        curl_easy_setopt(curl, CURLOPT_PROXY, proxy.c_str());
    if (noProxy)
        curl_easy_setopt(curl, CURLOPT_NOPROXY, noProxy);
    if (!m_options.userAgent.empty())
        curl_easy_setopt(curl, CURLOPT_USERAGENT, m_options.userAgent.c_str());
    Setup setup { m_options.receiveBuffer, &response.socketOptions };
    curl_easy_setopt(curl, CURLOPT_SOCKOPTFUNCTION, setUpSocket);
    curl_easy_setopt(curl, CURLOPT_SOCKOPTDATA, &setup);
#ifdef __WIIU__
    curl_easy_setopt(curl, CURLOPT_CLOSESOCKETFUNCTION, closeSocket);
#endif

    CURLcode result = curl_easy_perform(curl);
    curl_slist_free_all(headers);
    curl_slist_free_all(transfer.trimmed);
    // Over HTTP/2 a cut answer ends in a stream error rather than the write error.
    if (transfer.cut)
        result = CURLE_OK;
    if (transfer.whole && result != CURLE_OK)
        keepRange(transfer);
    if (transfer.misplaced)
        snprintf(message, sizeof(message), "the answer's range starts at byte %lld, not at %lld",
            static_cast<long long>(transfer.rangeStart), static_cast<long long>(offset));
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    response.status = !status && (result == CURLE_OK || result == CURLE_PARTIAL_FILE) ? 206 : static_cast<int>(status);
    if (response.status == 200)
        response.fileSize = transfer.contentLength;
    if (transfer.whole && response.status == 200) {
        response.whole = true;
        response.fileSize = static_cast<int64_t>(response.body.size());
    }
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
    if (result != CURLE_OK) {
        response.error = message[0] ? message : curl_easy_strerror(result);
        if (!response.status || transfer.misplaced)
            response.body.clear();
    }
    // A cut answer's connection goes with the handle: over HTTP/2 the next request on it got no
    // bytes until the stall limit gave up on it.
    if (transfer.cut) {
        curl_easy_cleanup(curl);
        m_handle = nullptr;
    }
    ++m_requests;
    return response;
}

} // namespace Media
