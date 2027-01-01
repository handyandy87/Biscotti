// Getting a URL's whole answer, for the HLS stream. Behind an interface so tests can hand the
// stream playlists and segments of their own.
//
// Internal.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Media {

struct Response {
    // The HTTP status, 0 when nothing answered.
    int status { 0 };
    std::vector<uint8_t> body;
    // The URL the answer came from after redirects, empty when it's the one asked for.
    std::string url;
    // Why nothing answered, or what went wrong on the way.
    std::string error;
    // Seconds from the start of the request to the connection being made, TLS done, the first byte
    // of the answer and the last. connect and tls stay 0 on a connection that was open already.
    double connect { 0 };
    double tls { 0 };
    double firstByte { 0 };
    double total { 0 };
    bool newConnection { false };
    // The console's proxy the request went through, empty when it went direct or through a proxy
    // the caller named.
    std::string proxy;
    // On a new connection: its socket's receive buffer as the system reports it, and how each
    // socket option the fetcher set went. 0 and empty otherwise.
    int receiveBuffer { 0 };
    std::string socketOptions;
    // With sampling on, the bytes waiting in the socket's receive buffer as each piece of the body
    // came in, the most and the average. Near the receive buffer means the app reads too slowly,
    // near 0 that the network is what holds it back. -1 without samples.
    int queuedMost { -1 };
    int queuedAverage { -1 };
    // Whether the transfer ran to the answer's end. A 2xx cut short by a dropped connection, a stop
    // or a limit isn't ok, whatever part of the body came.
    bool complete { true };
    // The body went past a size limit, which asking again gets the same way.
    bool overLimit { false };

    bool ok() const { return complete && status >= 200 && status < 300; }
};

// The URL a playlist's relative references resolve against: where the answer came from.
inline const std::string& answeredFrom(const Response& response, const std::string& asked)
{
    return response.url.empty() ? asked : response.url;
}

// Nothing answered, the server failed or it asked for less, which can pass, where any other 4xx
// says the same each time.
inline bool mayPass(int status)
{
    return !status || status >= 500 || status == 429;
}

// A whole-body fetch that got a 2xx but didn't run to its end or ended in a transfer error, cut
// short, stalled or reset, fails like one nothing answered: status 0 and no body. One over a size
// limit keeps its 2xx, which doesn't pass. Range readers that keep a partial body don't use it.
inline void failCutShort(Response& response)
{
    if (response.status < 200 || response.status >= 300 || (response.complete && response.error.empty()))
        return;
    response.body.clear();
    if (!response.overLimit)
        response.status = 0;
}

// A whole answer cut to length bytes from offset (to its end when length is 0), for a server that
// sent all of it for a range. A 206 is the range already. One that doesn't reach offset fails.
inline void cutRange(Response& response, uint64_t offset, uint64_t length)
{
    if (response.status != 200)
        return;
    uint64_t size = response.body.size();
    if (offset > size || (length && length > size - offset)) {
        response.status = 416;
        response.error = "the answer is shorter than the range asked for";
        response.body.clear();
        return;
    }
    uint64_t end = length ? offset + length : size;
    response.body.erase(response.body.begin() + static_cast<ptrdiff_t>(end), response.body.end());
    response.body.erase(response.body.begin(), response.body.begin() + static_cast<ptrdiff_t>(offset));
}

// Ceilings one request adds to a fetcher's own: the most body bytes, after any decompression, and
// the most seconds the whole request takes. 0 for none.
struct Limits {
    size_t maxBody { 0 };
    long totalSeconds { 0 };
};

namespace Hls {
constexpr Limits kPlaylistLimits { 16 * 1024 * 1024, 60 };
constexpr Limits kSegmentLimits { 64 * 1024 * 1024, 300 };
}

class Fetcher {
public:
    virtual ~Fetcher() = default;
    // Blocks until the answer is all in, it fails, or stop turns true.
    virtual Response get(const std::string& url, const std::atomic<bool>& stop) = 0;
    // length bytes from offset, or from offset to the end when length is 0. Fetchers without ranges
    // of their own get the whole answer and cut it.
    virtual Response getRange(const std::string& url, uint64_t offset, uint64_t length, const std::atomic<bool>& stop)
    {
        Response response = get(url, stop);
        cutRange(response, offset, length);
        return response;
    }
    // get and getRange under limits. A fetcher with nothing to limit, like a fake or a replay,
    // leaves them.
    virtual Response getLimited(const std::string& url, const Limits&, const std::atomic<bool>& stop) { return get(url, stop); }
    virtual Response getRangeLimited(const std::string& url, uint64_t offset, uint64_t length, const Limits&, const std::atomic<bool>& stop)
    {
        return getRange(url, offset, length, stop);
    }
};

} // namespace Media
