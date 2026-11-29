// Mac checks of CurlFetcher's connection pool and its default console proxy, against HTTP servers
// on the loopback that keep connections open and count them.
#include "ConsoleProxy.h"
#include "CurlFetcher.h"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace Media;

static int failures;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

static double nowMs()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Answers every request on a connection with 200 and "ok" after delayMs, and keeps the connection
// open for the next. Counts the connections it accepted, when each came, and the first line of
// each request, which for a proxy request is the whole URL.
class Server {
public:
    explicit Server(int delayMs = 0)
        : m_delayMs(delayMs)
    {
        m_listener = socket(AF_INET, SOCK_STREAM, 0);
        int on = 1;
        setsockopt(m_listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
        sockaddr_in address { };
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(m_listener, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        socklen_t length = sizeof(address);
        getsockname(m_listener, reinterpret_cast<sockaddr*>(&address), &length);
        m_port = ntohs(address.sin_port);
        listen(m_listener, 16);
        m_accepter = std::thread([this] { accepting(); });
    }

    ~Server()
    {
        m_quit = true;
        m_accepter.join();
        for (auto& thread : m_clients)
            thread.join();
        close(m_listener);
    }

    int port() const { return m_port; }
    std::string url(const std::string& path = "/") const { return "http://127.0.0.1:" + std::to_string(m_port) + path; }

    int accepted()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return static_cast<int>(m_acceptTimes.size());
    }

    std::vector<double> acceptTimes()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_acceptTimes;
    }

    std::vector<std::string> requests()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_requests;
    }

private:
    void accepting()
    {
        while (!m_quit) {
            pollfd waiting { m_listener, POLLIN, 0 };
            if (poll(&waiting, 1, 20) <= 0)
                continue;
            int client = accept(m_listener, nullptr, nullptr);
            if (client < 0)
                continue;
            {
                std::lock_guard<std::mutex> locker(m_lock);
                m_acceptTimes.push_back(nowMs());
            }
            m_clients.emplace_back([this, client] { serving(client); });
        }
    }

    void serving(int client)
    {
        std::string pending;
        while (!m_quit) {
            pollfd waiting { client, POLLIN, 0 };
            if (poll(&waiting, 1, 20) <= 0)
                continue;
            char chunk[2048];
            ssize_t got = recv(client, chunk, sizeof(chunk), 0);
            if (got <= 0)
                break;
            pending.append(chunk, static_cast<size_t>(got));
            size_t end;
            while ((end = pending.find("\r\n\r\n")) != std::string::npos) {
                std::string line = pending.substr(0, pending.find("\r\n"));
                pending.erase(0, end + 4);
                {
                    std::lock_guard<std::mutex> locker(m_lock);
                    m_requests.push_back(line);
                }
                if (m_delayMs)
                    std::this_thread::sleep_for(std::chrono::milliseconds(m_delayMs));
                static const char answer[] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
                send(client, answer, sizeof(answer) - 1, 0);
            }
        }
        close(client);
    }

    int m_delayMs { 0 };
    int m_listener { -1 };
    int m_port { 0 };
    std::atomic<bool> m_quit { false };
    std::thread m_accepter;
    std::vector<std::thread> m_clients;
    std::mutex m_lock;
    std::vector<double> m_acceptTimes;
    std::vector<std::string> m_requests;
};

static CurlFetcher::Options pooled()
{
    CurlFetcher::Options options;
    options.pool = true;
    return options;
}

static std::atomic<bool> never { false };

// Pooled fetchers share TLS sessions but not connections, so a second fetcher opens its own while
// the first keeps its idle one.
static void twoFetchersOwnConnections()
{
    CurlFetcher::setPoolEnabled(true);
    Server server;
    CurlFetcher first(pooled());
    Response a = first.get(server.url("/a"), never);
    CHECK(a.ok());
    CHECK(a.newConnection);
    {
        CurlFetcher second(pooled());
        Response b = second.get(server.url("/b"), never);
        CHECK(b.ok());
        CHECK(b.newConnection);
    }
    Response c = first.get(server.url("/c"), never);
    CHECK(c.ok());
    CHECK(!c.newConnection);
    CHECK(server.accepted() == 2);
    CHECK(server.requests().size() == 3);
}

static void poolOffAndUnpooledOpenOwn()
{
    CurlFetcher::setPoolEnabled(false);
    {
        Server server;
        CurlFetcher first(pooled());
        CurlFetcher second(pooled());
        CHECK(first.get(server.url(), never).ok());
        CHECK(second.get(server.url(), never).ok());
        CHECK(server.accepted() == 2);
    }
    CurlFetcher::setPoolEnabled(true);
    {
        Server server;
        CurlFetcher first { CurlFetcher::Options() };
        CurlFetcher second { CurlFetcher::Options() };
        CHECK(first.get(server.url(), never).ok());
        CHECK(second.get(server.url(), never).ok());
        CHECK(server.accepted() == 2);
    }
}

// Four threads asking a cold host at once each open a connection right away, pooled or not, and
// each reuses its own for the next rounds.
static void coldStartConnectsAtOnce()
{
    for (bool pool : { true, false }) {
        CurlFetcher::setPoolEnabled(pool);
        Server server(200);
        std::vector<std::thread> threads;
        std::atomic<int> okays { 0 };
        for (int n = 0; n < 4; ++n) {
            threads.emplace_back([&] {
                CurlFetcher fetcher(pooled());
                for (int round = 0; round < 3; ++round) {
                    if (fetcher.get(server.url(), never).ok())
                        ++okays;
                }
            });
        }
        for (auto& thread : threads)
            thread.join();
        CHECK(okays == 12);
        auto times = server.acceptTimes();
        CHECK(times.size() == 4);
        if (times.size() == 4)
            CHECK(times[3] - times[0] < 150);
    }
    CurlFetcher::setPoolEnabled(true);
}

// A host that stalls its first answer doesn't hold another pooled request to it.
static void stalledHostHoldsNoOther()
{
    CurlFetcher::setPoolEnabled(true);
    Server server(1500);
    std::thread slow([&] {
        CurlFetcher fetcher(pooled());
        fetcher.get(server.url(), never);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    double began = nowMs();
    std::thread other([&] {
        CurlFetcher fetcher(pooled());
        fetcher.get(server.url(), never);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    auto times = server.acceptTimes();
    CHECK(times.size() == 2);
    if (times.size() == 2)
        CHECK(times[1] - began < 300);
    slow.join();
    other.join();
}

static void proxyApplied()
{
    CurlFetcher::setConsoleProxyEnabled(true);
    Server proxy;
    Server lan;
    int port = proxy.port();
    Biscotti::Net::setConsoleProxySource([port] { return Biscotti::Net::ConsoleProxy { true, "127.0.0.1", port }; });

    {
        CurlFetcher fetcher { CurlFetcher::Options() };
        Response response = fetcher.get("http://printer.example/path?x=1", never);
        CHECK(response.ok());
        CHECK(response.proxy == "http://127.0.0.1:" + std::to_string(port));
        auto seen = proxy.requests();
        CHECK(seen.size() == 1 && seen[0] == "GET http://printer.example/path?x=1 HTTP/1.1");
    }
    {
        // This machine and the local network stay off it.
        CurlFetcher fetcher { CurlFetcher::Options() };
        Response response = fetcher.get(lan.url("/direct"), never);
        CHECK(response.ok());
        CHECK(response.proxy.empty());
        auto seen = lan.requests();
        CHECK(seen.size() == 1 && seen[0] == "GET /direct HTTP/1.1");
        CHECK(proxy.requests().size() == 1);
    }
    {
        // A proxy the caller named wins, and the console's is left out of it.
        Server own;
        CurlFetcher::Options options;
        options.proxy = "http://127.0.0.1:" + std::to_string(own.port());
        CurlFetcher fetcher(options);
        Response response = fetcher.get("http://other.example/", never);
        CHECK(response.ok());
        CHECK(response.proxy.empty());
        CHECK(own.requests().size() == 1);
        CHECK(proxy.requests().size() == 1);
    }
    {
        CurlFetcher::Options options;
        options.consoleProxy = false;
        CurlFetcher fetcher(options);
        Response response = fetcher.get("http://127.0.0.1:" + std::to_string(lan.port()) + "/again", never);
        CHECK(response.ok());
        CHECK(response.proxy.empty());
        CHECK(proxy.requests().size() == 1);
    }
    {
        // The switch turns it off for everyone.
        CurlFetcher::setConsoleProxyEnabled(false);
        CurlFetcher fetcher { CurlFetcher::Options() };
        Response response = fetcher.get("http://printer.example/", never);
        CHECK(!response.ok());
        CHECK(response.proxy.empty());
        CHECK(proxy.requests().size() == 1);
        CurlFetcher::setConsoleProxyEnabled(true);
    }
    {
        // A proxy that's off, or has no host, changes nothing.
        Biscotti::Net::setConsoleProxySource([] { return Biscotti::Net::ConsoleProxy { true, "", 8080 }; });
        CurlFetcher fetcher { CurlFetcher::Options() };
        Response response = fetcher.get("http://printer.example/", never);
        CHECK(!response.ok());
        CHECK(response.proxy.empty());
        CHECK(proxy.requests().size() == 1);
    }
    Biscotti::Net::setConsoleProxySource({ });
}

// What the console's proxy is kept off, decided here and not by the libcurl version.
static void proxyBypass()
{
    CHECK(CurlFetcher::keepsOffProxy("http://127.0.0.1:8080/a"));
    CHECK(CurlFetcher::keepsOffProxy("http://localhost/a"));
    CHECK(CurlFetcher::keepsOffProxy("http://LocalHost./a"));
    CHECK(CurlFetcher::keepsOffProxy("https://user:pw@192.168.1.5:443/a?b=c"));
    CHECK(CurlFetcher::keepsOffProxy("http://10.1.2.3"));
    CHECK(CurlFetcher::keepsOffProxy("http://172.16.0.1/"));
    CHECK(CurlFetcher::keepsOffProxy("http://172.31.255.255/"));
    CHECK(CurlFetcher::keepsOffProxy("http://169.254.1.1/"));
    CHECK(CurlFetcher::keepsOffProxy("http://printer.local/"));
    CHECK(!CurlFetcher::keepsOffProxy("http://172.32.0.1/"));
    CHECK(!CurlFetcher::keepsOffProxy("http://172.15.0.1/"));
    CHECK(!CurlFetcher::keepsOffProxy("http://192.169.0.1/"));
    CHECK(!CurlFetcher::keepsOffProxy("http://8.8.8.8/"));
    CHECK(!CurlFetcher::keepsOffProxy("http://printer.example/path"));
    CHECK(!CurlFetcher::keepsOffProxy("http://127.0.0.1.example.com/"));
    CHECK(!CurlFetcher::keepsOffProxy("http://[::1]:80/"));
    CHECK(!CurlFetcher::keepsOffProxy("not a url"));
}

int main()
{
    signal(SIGPIPE, SIG_IGN);
    // libcurl reads these when a fetcher names no proxy, which would send the local servers' requests elsewhere.
    for (const char* name : { "http_proxy", "HTTP_PROXY", "https_proxy", "HTTPS_PROXY", "all_proxy", "ALL_PROXY", "no_proxy", "NO_PROXY" })
        unsetenv(name);
    CurlFetcher::setLog([](const std::string& line) { std::printf("log: %s\n", line.c_str()); });
    twoFetchersOwnConnections();
    poolOffAndUnpooledOpenOwn();
    coldStartConnectsAtOnce();
    stalledHostHoldsNoOther();
    proxyApplied();
    proxyBypass();
    std::printf(failures ? "curl-pool-test: %d failed\n" : "curl-pool-test: ok\n", failures);
    return failures ? 1 : 0;
}
