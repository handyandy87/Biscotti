// RangeFetcher over libcurl, set up the way CurlFetcher sets up its requests and with the same
// options: headers (trimmed on a redirect to another origin), timeouts, proxy and the console's
// proxy, with one handle for every request, so the connection to a file's host gets reused. It
// takes no body limit, Accept-Encoding or HTTP version from them: a range is the file's own bytes.

#pragma once

#include "CurlFetcher.h"
#include "RangeFetcher.h"

#include <atomic>

namespace Media {

class CurlRangeFetcher final : public RangeFetcher {
public:
    explicit CurlRangeFetcher(CurlFetcher::Options);
    ~CurlRangeFetcher();

    RangeResponse getRange(const std::string& url, int64_t offset, size_t length, const std::atomic<bool>& stop) override;
    RangeResponse getRangeOrWhole(const std::string& url, int64_t offset, size_t length, size_t wholeMost, const std::atomic<bool>& stop) override;
    Counts counts() const override { return { m_requests.load(), m_received.load() }; }

private:
    RangeResponse perform(const std::string& url, int64_t offset, size_t length, size_t wholeMost, const std::atomic<bool>& stop);

    CurlFetcher::Options m_options;
    void* m_handle { nullptr };
    std::atomic<unsigned> m_requests { 0 };
    std::atomic<int64_t> m_received { 0 };
};

} // namespace Media
