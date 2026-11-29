// Biscotti::Net: the network for a native app with no WebKit. Whether the console's link is up and
// a wait for it, the receive buffer setup for an app's own sockets, a small HTTP GET over libcurl
// with request headers, a body callback, timeouts and cancel, and UDP discovery of servers on the
// local network.
//
// get() is the player's CurlFetcher with a header list and callbacks; tuneSocket() is the setup its
// sockets get (SO_WINSCALE, SO_TCPSACK, then SO_RCVBUF 128 KB, read back). A process gets about 32
// sockets, and curl takes one for each connection it keeps open, so an app that opens its own
// leaves room. Everything runs on the calling thread, and a get() blocks until it ends.
//
// get() sends through the console's own proxy when it has one on, except to this machine and the
// local network (ConsoleProxy.h), and resumes TLS sessions from one pool every thread shares.
//
// Env switches (env.txt): NET_TUNE=0 leaves every socket on the system's 8 KB receive buffer.
// NET_POOL=0 stops the threads sharing TLS sessions. NET_PROXY=0 sends every request direct.
//
// Provisional.
#pragma once

#include "ConsoleProxy.h"
#include "Discovery.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Biscotti::Net {

// The console's link: up with an address, or down. On the Mac, the first interface that's up and
// isn't loopback.
struct Link {
    bool up { false };
    // Host byte order.
    uint32_t address { 0 };
};

Link link();
// "a.b.c.d".
std::string formatAddress(uint32_t);

// Waits for the link to come up, asking the console to connect if it isn't, for up to timeoutMs.
// Returns whether it's up. elapsedMs gets how long the wait took.
bool waitUp(unsigned timeoutMs, unsigned* elapsedMs = nullptr);

// Where link() and waitUp() ask, for a test. Pass an empty function to put the system back.
void setLinkSource(std::function<Link()>);

// Where this namespace's log lines go: the app's log on the console, stderr on the Mac. A test
// takes them here.
void setLog(std::function<void(const std::string&)>);

// Whether tuneSocket() does anything and get() does it for its sockets. On unless NET_TUNE=0; this
// overrides the switch.
bool tuning();
void setTuning(bool);

// Sets a TCP socket up before it connects, since the window scale option only goes out on the SYN.
// Returns the receive buffer the system reports after, 0 when it couldn't be read. With tuning off
// the socket keeps the system's own. Logs one "net: socket" line the first time and each time how it
// goes changes. Close the socket with closeSocket() so the open count stays right.
int tuneSocket(int fd, std::string* said = nullptr);
int closeSocket(int fd);
// Sockets set up through here and by get(), not closed yet. Counted on the console only; 0 on the
// Mac.
int openSockets();

// The default for the cancel argument: never.
inline const std::atomic<bool>& noCancel()
{
    static const std::atomic<bool> never { false };
    return never;
}

struct GetOptions {
    // Lines sent with the request, each "Name: value".
    std::vector<std::string> headers;
    std::string userAgent;
    // PEM roots for https; empty uses libcurl's own, which has none on the console. The player's is
    // /vol/content/ca-bundle.crt in an app that ships one.
    std::string caFile;
    // A proxy URL, or empty for the console's own proxy when it has one on.
    std::string proxy;
    unsigned connectSeconds { 10 };
    // A request that goes this long without a byte gives up.
    unsigned stallSeconds { 15 };
    // A request that takes this long in all gives up. 0 for no limit.
    unsigned timeoutSeconds { 0 };
    // A body past this many bytes stops the request and comes back with an error. 0 for no limit.
    size_t maxBody { 0 };
    // Gets each piece of the body as it comes, in place of GetResult::body. Returning false stops
    // the request.
    std::function<bool(const uint8_t*, size_t)> onBody;
    // Gets each header line of the answer, without its line end.
    std::function<void(const std::string&)> onHeader;
};

struct GetResult {
    // The HTTP status, 0 when nothing answered.
    int status { 0 };
    // Why nothing answered, or what went wrong on the way.
    std::string error;
    // The body, unless onBody took it.
    std::vector<uint8_t> body;
    // Body bytes received, with or without onBody.
    uint64_t bytes { 0 };
    // From the start to the connection made, to the TLS handshake done (0 for http), to the first
    // byte, and to the end.
    double connectMs { 0 };
    double tlsMs { 0 };
    double firstByteMs { 0 };
    double totalMs { 0 };
    // The receive buffer the system reports for the connection, 0 when it was open already.
    int receiveBuffer { 0 };
    std::string socketOptions;
    bool cancelled { false };
    // True when the request opened a connection, false when it reused one a call left idle.
    bool newConnection { false };
    // The console's proxy the request went through, empty when it went direct.
    std::string proxy;

    // A 2xx that came through whole: a body cut short by cancel, a timeout or a limit has a status
    // and an error.
    bool ok() const { return status >= 200 && status < 300 && error.empty(); }
};

// A GET of url, following up to five redirects. Stops when cancel turns true. Calls share the
// connections the host keeps open, across threads, for as long as a thread's own handle isn't idle for
// 30 seconds, and GetResult::newConnection says which a call got. The first calls to a host that
// nothing has answered yet wait up to three seconds for the first one, so a cold start from several
// threads opens one connection.
GetResult get(const std::string& url, const GetOptions& = { }, const std::atomic<bool>& cancel = noCancel());

// One answer to a discovery probe.
struct Found {
    std::string address;
    uint16_t port { 0 };
    std::string data;
    unsigned elapsedMs { 0 };
};

struct DiscoverResult {
    std::vector<Found> found;
    // Empty when the run ended without a fault; "network", "socket" or "timeout" with nothing found.
    std::string error;
};

// Sends the request's probe to the broadcast addresses of the local network and collects the
// answers until its timeout, on the calling thread. platform is for a test, null for the system's.
// See Discovery.h for what a request holds and what's refused.
DiscoverResult discover(const Discovery::Request&, const std::atomic<bool>& cancel = noCancel(), Discovery::Platform* = nullptr);

} // namespace Biscotti::Net
