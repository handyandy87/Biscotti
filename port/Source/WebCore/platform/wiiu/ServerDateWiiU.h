// Which Date: header in a response may set the console's clock. Through a proxy, curl hands the
// header callback the proxy's CONNECT reply too, before the TLS handshake with the host, so a Date:
// there is the proxy's. A Date: waits for the empty line that ends its block of headers and counts
// only when curl has the host's response code by then. At the end of a CONNECT reply it has none,
// since that code is CURLINFO_HTTP_CONNECTCODE's. Plain C++, so the Mac test runs it against curl.

#pragma once

#include <ctime>

namespace WebCore {

class ServerDateWiiU {
public:
    // A Date: line in the block coming in, as curl_getdate read it.
    void sawDate(time_t date) { m_date = date; }

    // The block's empty line, with CURLINFO_RESPONSE_CODE as it is then. The date to take, or 0.
    time_t blockEnded(long responseCode)
    {
        time_t date = responseCode > 0 ? m_date : 0;
        m_date = 0;
        return date;
    }

private:
    time_t m_date { 0 };
};

} // namespace WebCore
