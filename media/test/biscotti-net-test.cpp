// BiscottiNet.h on the Mac: the link wait against a fake link, the socket setup with tuning on and off,
// get() against a server this test starts on the loopback (headers both ways, a body callback,
// redirects, a stopped body, cancel, the stall and total timeouts, the body limit) and a discovery
// run against a UDP responder on the loopback.

#include "BiscottiNet.h"
#include "CurlFetcher.h"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <cstring>
#include <mutex>
#include <netinet/in.h>
#include <set>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

int failures = 0;

// macOS has no MSG_NOSIGNAL; a peer that hung up there gets SIGPIPE ignored in main instead.
#ifdef MSG_NOSIGNAL
constexpr int kNoSignal = MSG_NOSIGNAL;
#else
constexpr int kNoSignal = 0;
#endif

void check(bool ok, const char* what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        ++failures;
    }
}

double nowMs()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// An HTTP server on 127.0.0.1, a thread a connection.
//   /ok        "hello"
//   /keep      "hello", then waits for the next request on the same connection
//   /close     "hello" with Connection: close, as a server that hangs up after its answer
//   /headers   200 with a body of "seen" when the request had X-Net-Test: 1, else "missing"
//   /redirect  302 to /ok
//   /big       4 MiB
//   /slow      the headers and 5 of 10 bytes, then nothing for 2 s
//   /stall     the headers, then nothing for 2 s
//   other      404
class Server {
public:
    Server()
    {
        m_fd = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        setsockopt(m_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        sockaddr_in address = { };
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(m_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        socklen_t length = sizeof(address);
        getsockname(m_fd, reinterpret_cast<sockaddr*>(&address), &length);
        m_port = ntohs(address.sin_port);
        listen(m_fd, 8);
        m_thread = std::thread([this] { accept(); });
    }
    ~Server()
    {
        m_stop = true;
        shutdown(m_fd, SHUT_RDWR);
        close(m_fd);
        m_thread.join();
        for (auto& thread : m_clients)
            thread.join();
    }
    std::string url(const char* path) const { return "http://127.0.0.1:" + std::to_string(m_port) + path; }

private:
    void accept()
    {
        while (!m_stop) {
            int client = ::accept(m_fd, nullptr, nullptr);
            if (client < 0)
                return;
            m_clients.emplace_back([this, client] { serve(client); });
        }
    }

    static void sendAll(int fd, const std::string& text) { send(fd, text.data(), text.size(), kNoSignal); }

    void serve(int fd)
    {
        // /keep answers again on the same connection until the client hangs up.
        for (bool again = true; again;) {
            again = serveOne(fd);
        }
        close(fd);
    }

    bool serveOne(int fd)
    {
        std::string request;
        char buffer[1024];
        while (request.find("\r\n\r\n") == std::string::npos) {
            ssize_t got = recv(fd, buffer, sizeof(buffer), 0);
            if (got <= 0)
                return false;
            request.append(buffer, static_cast<size_t>(got));
        }
        std::string path = request.substr(request.find(' ') + 1);
        path = path.substr(0, path.find(' '));
        auto reply = [&](const std::string& status, const std::string& extra, const std::string& body) {
            sendAll(fd, "HTTP/1.1 " + status + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nX-Reply: yes\r\n" + extra + "\r\n" + body);
        };
        if (path == "/keep") {
            reply("200 OK", "", "hello");
            return true;
        }
        if (path == "/ok")
            reply("200 OK", "", "hello");
        else if (path == "/close")
            reply("200 OK", "Connection: close\r\n", "hello");
        else if (path == "/headers")
            reply("200 OK", "", request.find("X-Net-Test: 1") != std::string::npos ? "seen" : "missing");
        else if (path == "/redirect")
            reply("302 Found", "Location: /ok\r\n", "");
        else if (path == "/big") {
            size_t total = 4 * 1024 * 1024;
            sendAll(fd, "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(total) + "\r\nConnection: close\r\n\r\n");
            std::string chunk(16384, 'x');
            for (size_t sent = 0; sent < total; sent += chunk.size())
                if (send(fd, chunk.data(), chunk.size(), kNoSignal) <= 0)
                    break;
        } else if (path == "/slow" || path == "/stall") {
            sendAll(fd, "HTTP/1.1 200 OK\r\nContent-Length: 10\r\nConnection: close\r\n\r\n");
            if (path == "/slow")
                sendAll(fd, "12345");
            std::this_thread::sleep_for(std::chrono::milliseconds(2000));
        } else
            reply("404 Not Found", "", "no");
        return false;
    }

    int m_fd { -1 };
    uint16_t m_port { 0 };
    std::atomic<bool> m_stop { false };
    std::thread m_thread;
    std::vector<std::thread> m_clients;
};

// The system's UDP socket and network, with the loopback as the only place a probe goes.
class LoopbackPlatform final : public Biscotti::Discovery::Platform {
public:
    LoopbackPlatform() : m_system(Biscotti::Discovery::systemPlatform()) { }
    Biscotti::Discovery::Network network() override { return { true, 0x7f000001, 0xff000000 }; }
    std::unique_ptr<Biscotti::Discovery::Socket> socket() override { return m_system->socket(); }
    uint64_t nowMs() override { return m_system->nowMs(); }
    std::vector<uint32_t> destinations(const Biscotti::Discovery::Network&) override { return { 0x7f000001 }; }

private:
    std::unique_ptr<Biscotti::Discovery::Platform> m_system;
};

std::vector<std::string> lines;
std::mutex linesLock;

bool logged(const char* text)
{
    std::lock_guard<std::mutex> locker(linesLock);
    for (auto& line : lines)
        if (line.find(text) != std::string::npos)
            return true;
    return false;
}

void testLink()
{
    using Biscotti::Net::Link;
    Biscotti::Net::setLinkSource([] { return Link { false, 0 }; });
    unsigned waited = 0;
    check(!Biscotti::Net::waitUp(120, &waited), "a link that stays down times out");
    check(waited >= 100 && waited < 600, "the wait takes about its timeout");
    check(logged("link still down"), "a down link is logged");

    double began = nowMs();
    Biscotti::Net::setLinkSource([began] { return nowMs() - began > 200 ? Link { true, 0xc0a80105 } : Link { false, 0 }; });
    check(Biscotti::Net::waitUp(2000, &waited), "a link that comes up inside the timeout is up");
    check(waited >= 150 && waited < 1000, "the wait ends when the link comes up");
    check(logged("link up in") && logged("192.168.1.5"), "an up link is logged with its address");
    check(Biscotti::Net::formatAddress(0xc0a80105) == "192.168.1.5", "an address formats as a dotted quad");

    Biscotti::Net::setLinkSource([] { return Link { true, 1 }; });
    check(Biscotti::Net::waitUp(0, &waited) && waited < 50, "a link that is up returns at once");
    Biscotti::Net::setLinkSource({ });
}

void testTuning()
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    int before = Biscotti::Net::openSockets();
    Biscotti::Net::setTuning(true);
    check(Biscotti::Net::tuning(), "tuning turns on");
    std::string said;
    int on = Biscotti::Net::tuneSocket(fd, &said);
    check(on > 0, "a tuned socket reports a receive buffer");
    check(said.find("SO_RCVBUF") != std::string::npos, "tuning says which options it set");
#ifdef __WIIU__
    check(Biscotti::Net::openSockets() == before + 1, "a tuned socket counts as open");
#endif
    check(logged("socket tuning on"), "tuning is logged as on");
    Biscotti::Net::closeSocket(fd);
    check(Biscotti::Net::openSockets() == before, "closing it leaves the count where it was");

    fd = socket(AF_INET, SOCK_STREAM, 0);
    Biscotti::Net::setTuning(false);
    said.clear();
    int off = Biscotti::Net::tuneSocket(fd, &said);
    check(said.find("SO_RCVBUF") == std::string::npos, "tuning off asks for no buffer");
    check(off > 0, "an untuned socket still reports its own");
    check(logged("socket tuning off"), "tuning is logged as off");
    Biscotti::Net::closeSocket(fd);
    Biscotti::Net::setTuning(true);
}

void testGet(Server& server)
{
    using namespace Biscotti::Net;
    GetResult ok = get(server.url("/ok"));
    check(ok.ok() && ok.status == 200, "a GET answers 200");
    check(std::string(ok.body.begin(), ok.body.end()) == "hello" && ok.bytes == 5, "the body comes back whole");
    check(ok.totalMs > 0 && ok.receiveBuffer > 0, "the result has times and the receive buffer");
    check(logged("net: get socket tuning on"), "a new connection's tuning is logged");

    // A socket set up the same way as the GET's says so once between the two, not at each call.
    size_t before;
    {
        std::lock_guard<std::mutex> locker(linesLock);
        before = lines.size();
    }
    for (int round = 0; round < 3; ++round) {
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        Biscotti::Net::tuneSocket(fd);
        Biscotti::Net::closeSocket(fd);
        get(server.url("/close"));
    }
    {
        std::lock_guard<std::mutex> locker(linesLock);
        size_t socketLines = 0;
        std::set<std::string> states;
        for (size_t at = before; at < lines.size(); ++at) {
            size_t found = lines[at].find("socket tuning");
            if (found == std::string::npos)
                continue;
            ++socketLines;
            states.insert(lines[at].substr(found));
        }
        // A system whose two kinds of socket report differently has two states to log.
        check(states.size() > 1 || socketLines <= 1, "tuneSocket and get don't log the same state again for each other");
    }

    GetResult closing = get(server.url("/close"));
    check(closing.ok() && closing.receiveBuffer > 0, "the receive buffer is reported when the server closes after its answer");

    // The server keeps /keep open, so the second GET on a thread rides the first one's connection.
    GetResult first = get(server.url("/keep"));
    GetResult again = get(server.url("/keep"));
    check(again.ok() && !again.newConnection, "a repeat GET on one thread reuses the connection");
    check(again.connectMs == 0, "a reused connection has no connect time");
    // Connections stay with a thread's handle, pool on or off, so another thread opens its own.
    bool otherNew = false;
    std::thread([&] { otherNew = get(server.url("/keep")).newConnection; }).join();
    check(otherNew, "another thread opens its own connection with the pool on");
    ::Media::CurlFetcher::setPoolEnabled(false);
    bool offNew = false;
    std::thread([&] { offNew = get(server.url("/keep")).newConnection; }).join();
    check(offNew, "with the pool off another thread opens its own connection");
    ::Media::CurlFetcher::setPoolEnabled(true);
    check(first.ok() && first.newConnection, "a thread's first GET opens a connection");

    GetOptions options;
    options.headers = { "X-Net-Test: 1" };
    std::vector<std::string> answer;
    options.onHeader = [&](const std::string& line) { answer.push_back(line); };
    GetResult headers = get(server.url("/headers"), options);
    check(std::string(headers.body.begin(), headers.body.end()) == "seen", "a request header reaches the server");
    bool sawReply = false;
    for (auto& line : answer)
        sawReply |= line == "X-Reply: yes";
    check(sawReply && answer.front().rfind("HTTP/1.1 200", 0) == 0, "the answer's header lines come to onHeader");
    GetResult plain = get(server.url("/headers"));
    check(std::string(plain.body.begin(), plain.body.end()) == "missing", "no header is sent unless asked");

    GetResult redirect = get(server.url("/redirect"));
    check(redirect.ok() && redirect.bytes == 5, "a redirect is followed");
    GetResult missing = get(server.url("/nothing"));
    check(missing.status == 404 && !missing.ok(), "a 404 comes back as a status, not a fault");

    uint64_t seen = 0;
    GetOptions streamed;
    streamed.onBody = [&](const uint8_t*, size_t size) { seen += size; return true; };
    GetResult big = get(server.url("/big"), streamed);
    check(big.ok() && big.bytes == 4 * 1024 * 1024 && seen == big.bytes && big.body.empty(), "onBody takes the body and the result keeps none");

    streamed.onBody = [&](const uint8_t*, size_t size) { seen += size; return seen < 200000; };
    seen = 0;
    GetResult stopped = get(server.url("/big"), streamed);
    check(stopped.error == "stopped by the body callback" && stopped.bytes < 4 * 1024 * 1024, "a callback that returns false stops the request");

    // A GET from inside another's onBody and onHeader runs on a handle of its own and leaves the
    // outer transfer and its callbacks as they were.
    GetOptions outer;
    std::string inner;
    int innerHeaders = 0;
    seen = 0;
    outer.onHeader = [&](const std::string&) {
        if (!innerHeaders++) {
            GetResult nested = get(server.url("/ok"));
            inner += std::string(nested.body.begin(), nested.body.end());
        }
    };
    outer.onBody = [&](const uint8_t*, size_t size) {
        if (!seen) {
            GetResult nested = get(server.url("/ok"));
            inner += std::string(nested.body.begin(), nested.body.end());
        }
        seen += size;
        return true;
    };
    GetResult around = get(server.url("/big"), outer);
    check(around.ok() && around.bytes == 4 * 1024 * 1024 && seen == around.bytes && inner == "hellohello",
        "a GET from inside another's callbacks gets its answer and the outer one finishes whole");
    GetResult after = get(server.url("/ok"));
    check(after.ok() && std::string(after.body.begin(), after.body.end()) == "hello", "a GET after the nested ones works on the thread's handle");

    GetOptions limitedStream;
    limitedStream.maxBody = 1000000;
    seen = 0;
    limitedStream.onBody = [&](const uint8_t*, size_t size) { seen += size; return true; };
    GetResult overStream = get(server.url("/big"), limitedStream);
    check(overStream.error == "body over the limit" && seen <= 1000000, "a streamed body past the limit fails and stops short of it");

    GetOptions limited;
    limited.maxBody = 1000;
    GetResult over = get(server.url("/big"), limited);
    check(over.error == "body over the limit" && over.body.empty(), "a body past the limit fails");

    std::atomic<bool> cancel { false };
    std::thread canceller([&] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); cancel = true; });
    double began = nowMs();
    GetResult cancelled = get(server.url("/slow"), { }, cancel);
    canceller.join();
    check(cancelled.cancelled && !cancelled.ok() && nowMs() - began < 1800, "cancel ends a request that's waiting");

    GetOptions timed;
    timed.timeoutSeconds = 1;
    began = nowMs();
    GetResult late = get(server.url("/stall"), timed);
    check(!late.ok() && late.body.empty() && nowMs() - began < 1800, "the total timeout ends a request that never finishes");

    GetOptions refused;
    refused.connectSeconds = 1;
    GetResult nobody = get("http://127.0.0.1:1/", refused);
    check(nobody.status == 0 && !nobody.error.empty(), "a refused connection comes back with an error");
}

void testDiscover()
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in address = { };
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    socklen_t length = sizeof(address);
    getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length);
    uint16_t port = ntohs(address.sin_port);
    std::atomic<bool> done { false };
    std::thread responder([&] {
        timeval timeout { 0, 100000 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        char buffer[64];
        while (!done) {
            sockaddr_in from = { };
            socklen_t fromLength = sizeof(from);
            ssize_t got = recvfrom(fd, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&from), &fromLength);
            if (got == 4 && !memcmp(buffer, "who?", 4))
                sendto(fd, "here", 4, 0, reinterpret_cast<sockaddr*>(&from), fromLength);
        }
    });

    Biscotti::Discovery::Request request;
    request.port = port;
    request.probe = "who?";
    request.timeoutMs = 600;
    request.intervalMs = 0;
    LoopbackPlatform platform;
    auto result = Biscotti::Net::discover(request, Biscotti::Net::noCancel(), &platform);
    check(result.found.size() == 1 && result.found[0].data == "here" && result.found[0].address == "127.0.0.1" && result.found[0].port == port,
        "a responder on the loopback is found once");
    check(logged("net: discover"), "a discovery run logs its steps");

    request.probe = "nobody";
    auto none = Biscotti::Net::discover(request, Biscotti::Net::noCancel(), &platform);
    check(none.found.empty(), "a probe nobody answers finds nothing");

    done = true;
    responder.join();
    close(fd);
}

} // namespace

int main()
{
    signal(SIGPIPE, SIG_IGN);
    // A proxy in the environment would send the loopback requests somewhere else.
    for (const char* name : { "http_proxy", "HTTP_PROXY", "all_proxy", "ALL_PROXY" })
        unsetenv(name);
    Biscotti::Net::setLog([](const std::string& line) {
        std::lock_guard<std::mutex> locker(linesLock);
        lines.push_back(line);
    });
    testLink();
    testTuning();
    {
        Server server;
        testGet(server);
    }
    testDiscover();
    if (failures) {
        printf("biscotti-net-test: %d failed\n", failures);
        return 1;
    }
    printf("biscotti-net-test: pass\n");
    return 0;
}
