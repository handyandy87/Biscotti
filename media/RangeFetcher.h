// Getting part of a URL's answer through an HTTP Range request, for a file played from anywhere in
// it. Behind an interface so tests can hand the player files of their own.

#pragma once

#include "Fetcher.h"

namespace Media {

struct RangeResponse : Response {
    // The whole file's length, from the answer's Content-Range or, when the server sent the whole
    // file, its Content-Length. -1 when the answer didn't say.
    int64_t fileSize { -1 };
    // body is the whole file from its first byte, not the range: the server ignored Range and the
    // file was no longer than getRangeOrWhole's wholeMost. fileSize is body's size then.
    bool whole { false };
    // The answer's body bytes that came down the wire, the ones skipped to reach offset included.
    int64_t received { 0 };
};

class RangeFetcher {
public:
    struct Counts {
        unsigned requests { 0 };
        int64_t received { 0 };
    };

    virtual ~RangeFetcher() = default;
    // Up to length bytes of url from offset on, blocking the way Fetcher::get does. status is 206
    // for a range and 200 when the server ignored Range and sent the file, in which case the bytes
    // before offset get skipped and the rest cut off, so body is the same either way. Past the end
    // it's 416. body can come back short: the file ends, the server sent less, or the connection
    // dropped partway, which sets error too.
    virtual RangeResponse getRange(const std::string& url, int64_t offset, size_t length, const std::atomic<bool>& stop) = 0;
    // The same, except that a file the server sends whole in place of the range is read to its end
    // and answered whole when it's no longer than wholeMost. One that turns out longer gets the
    // range. A fetcher that can't tell answers the range.
    virtual RangeResponse getRangeOrWhole(const std::string& url, int64_t offset, size_t length, size_t wholeMost, const std::atomic<bool>& stop)
    {
        (void)wholeMost;
        return getRange(url, offset, length, stop);
    }
    // Requests finished and body bytes in over the fetcher's life, the bytes counted as they come,
    // for any thread. A fetcher that doesn't count says none.
    virtual Counts counts() const { return { }; }
};

} // namespace Media
