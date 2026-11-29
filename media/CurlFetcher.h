// Fetcher over libcurl: one handle for every request, so connections to the same hosts get reused.
// For the console that's the engine's own libcurl and CA bundle; the Mac checks give it a proxy.
//
// Two things a request does unless the caller says otherwise. With no proxy named it goes through the
// app's proxy setting when the app gave one, else the console's own (ConsoleProxy.h), except to this
// machine and the local network; NET_PROXY=0 in env.txt stops the console's. A fetcher with Options::pool on takes its TLS sessions from one cache the
// pooled fetchers of the process share, so a new connection to a host resumes another's session,
// and keeps its own connections; NET_POOL=0 in env.txt turns the pool off for every fetcher. Each
// says so in the log the first time.
//
// Internal.

#pragma once

#include "Fetcher.h"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace Media {

class CurlFetcher final : public Fetcher {
public:
    struct Options {
        // PEM roots; empty for libcurl's own.
        std::string caFile;
        // A proxy URL like socks5h://127.0.0.1:1080, or empty for none.
        std::string proxy;
        std::string userAgent;
        long connectSeconds { 10 };
        // A request that goes this long without a byte gives up.
        long stallSeconds { 15 };
        // A request that takes this long in all gives up, however slowly it trickles. 0 for no limit.
        long totalSeconds { 0 };
        // A body that grows past this many bytes, after any decompression, stops the request and
        // comes back with an error and no body. 0 for no limit.
        size_t maxBody { 0 };
        // The most bits a second a request takes in, for trying a slow connection. 0 for no limit.
        double rateLimit { 0 };
        // The receive buffer each socket asks for, set up the way SocketSetupWiiU.h says for the
        // player's sockets. 0 leaves the system's own, and below 0 takes the setup's default.
        int receiveBuffer { 0 };
        // Sample the bytes waiting in the socket as each piece of a body comes in.
        bool sampleQueue { false };
        // The most idle connections the handle keeps for reuse. 0 leaves curl's own.
        long maxIdleConnections { 0 };
        // Share TLS sessions with the other pooled fetchers in the process, so a new connection
        // resumes one another made, and keep up to six idle connections. Off for the player's own
        // fetches.
        bool pool { false };
        // Send through the console's proxy when the console has one on and `proxy` is empty.
        bool consoleProxy { true };
        // Lines sent with every request, each "Name: value".
        std::vector<std::string> headers;
        // Gets each piece of a body as it comes in, in place of Response::body, which stays empty.
        // Returning false ends the request with the error "stopped by the body callback".
        std::function<bool(const uint8_t*, size_t)> onBody;
        // Gets each header line of the answer, after the last redirect's, without its line end.
        std::function<void(const std::string&)> onHeader;
    };

    explicit CurlFetcher(Options);
    ~CurlFetcher();

    // Takes new options for the requests after this one, keeping the handle and its connections.
    void setOptions(Options options) { m_options = std::move(options); }

    Response get(const std::string& url, const std::atomic<bool>& stop) override;
    Response getRange(const std::string& url, uint64_t offset, uint64_t length, const std::atomic<bool>& stop) override;
    // The tighter of each limit and the options' own applies.
    Response getLimited(const std::string& url, const Limits&, const std::atomic<bool>& stop) override;
    Response getRangeLimited(const std::string& url, uint64_t offset, uint64_t length, const Limits&, const std::atomic<bool>& stop) override;
    // Where the fetchers' log lines go: the app's log on the console, stderr on the Mac. A test
    // takes them here. Pass an empty function to put the default back.
    static void setLog(std::function<void(const std::string&)>);
    // Whether pooled fetchers pool, and whether requests follow the console's proxy. Each is on unless
    // its env.txt switch is 0; these override the switch.
    static bool poolEnabled();
    static void setPoolEnabled(bool);
    static bool consoleProxyEnabled();
    static void setConsoleProxyEnabled(bool);
    // Whether a redirect to another origin drops the options' headers but the plain ones (RedirectHeaders.h).
    // On unless NET_REDIRECT_HEADERS is 0 in env.txt; the setter overrides it.
    static bool redirectHeadersTrimmed();
    static void setRedirectHeadersTrimmed(bool);
    // Whether the console's proxy is kept off a URL: this machine and the local network.
    static bool keepsOffProxy(const std::string& url);
    // An app's own proxy setting, for requests that name no proxy and leave Options::consoleProxy
    // on: a proxy URL, which can hold a user and password and so never goes in the log, or an
    // empty one with console true for the console's and false for none. Until an app sets one,
    // the console's.
    static void setAppProxy(const std::string& url, bool console);
    // The proxy a request goes through: own when the caller named one, else the app's, else the
    // console's while it's on. Empty for none. noProxy is the addresses kept off it for the
    // console's (CURLOPT_NOPROXY), null otherwise.
    static std::string requestProxy(const std::string& own, bool consoleProxy, const char*& noProxy);

    // A POST of body, with the options' headers, for an app's own API calls.
    Response post(const std::string& url, const std::string& body, const std::atomic<bool>& stop);

private:
    // range is curl's "first-last", or null for the whole answer. body makes it a POST.
    Response fetch(const std::string& url, const char* range, const std::atomic<bool>& stop, const std::string* body = nullptr,
        const Limits& limits = { });

    Options m_options;
    void* m_handle { nullptr };
};

} // namespace Media
