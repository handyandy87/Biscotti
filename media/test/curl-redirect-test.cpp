// Mac checks of what CurlFetcher and CurlRangeFetcher send after a redirect: a loopback server
// answers the first request with a redirect and records what each of the two requests carried.
// Then a server that sends its headers and stalls, for the range fetcher's overall time.
#include "CurlFetcher.h"
#include "CurlRangeFetcher.h"
#include "RedirectHeaders.h"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using namespace Media;

static int failures;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

static std::string readRequest(int client)
{
    std::string request;
    char chunk[2048];
    while (request.find("\r\n\r\n") == std::string::npos) {
        ssize_t got = recv(client, chunk, sizeof(chunk), 0);
        if (got <= 0)
            break;
        request.append(chunk, static_cast<size_t>(got));
    }
    return request;
}

// Answers two requests on one listener: a 302 to location, then a 200.
static void serve(int listener, std::string location, std::string* first, std::string* second)
{
    for (int turn = 0; turn < 2; ++turn) {
        int client = accept(listener, nullptr, nullptr);
        if (client < 0)
            return;
        (turn ? *second : *first) = readRequest(client);
        std::string answer = turn ? "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 2\r\n\r\nok"
                                  : "HTTP/1.1 302 Found\r\nConnection: close\r\nContent-Length: 0\r\nLocation: " + location + "\r\n\r\n";
        send(client, answer.data(), answer.size(), 0);
        close(client);
    }
}

struct Seen {
    int status { 0 };
    std::string first;
    std::string second;
    // Where the answer came from, and the port the server had.
    std::string answered;
    int port { 0 };
};

// The Location is built from the port, so it is a printf-style pattern: %d for the port. range
// asks with CurlRangeFetcher.
static Seen run(const char* pattern, bool trim, bool range = false)
{
    CurlFetcher::setRedirectHeadersTrimmed(trim);
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address { };
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    listen(listener, 2);
    socklen_t length = sizeof(address);
    getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length);
    int port = ntohs(address.sin_port);
    char location[128];
    std::snprintf(location, sizeof(location), pattern, port);
    Seen seen;
    std::thread server(serve, listener, std::string(location), &seen.first, &seen.second);
    CurlFetcher::Options options;
    options.headers = { "X-Emby-Token: secret-token", "Accept: */*" };
    options.connectSeconds = 3;
    options.totalSeconds = 10;
    std::atomic<bool> stop { false };
    std::string url = "http://127.0.0.1:" + std::to_string(port) + "/a";
    if (range) {
        CurlRangeFetcher fetcher(std::move(options));
        seen.status = fetcher.getRange(url, 0, 2, stop).status;
    } else {
        CurlFetcher fetcher(std::move(options));
        auto response = fetcher.get(url, stop);
        seen.status = response.status;
        seen.answered = response.url;
    }
    seen.port = port;
    close(listener);
    server.join();
    return seen;
}

// A server that sends a 206's headers and then nothing for three seconds. Returns how long the
// range fetcher with a 1 s overall time took, and whether it failed.
static double stalled(bool& failed)
{
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address { };
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    listen(listener, 1);
    socklen_t length = sizeof(address);
    getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length);
    int port = ntohs(address.sin_port);
    std::thread server([listener] {
        int client = accept(listener, nullptr, nullptr);
        if (client < 0)
            return;
        readRequest(client);
        std::string answer = "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 0-99/100\r\nContent-Length: 100\r\n\r\n";
        send(client, answer.data(), answer.size(), 0);
        std::this_thread::sleep_for(std::chrono::seconds(3));
        close(client);
    });
    CurlFetcher::Options options;
    options.totalSeconds = 1;
    CurlRangeFetcher fetcher(std::move(options));
    std::atomic<bool> stop { false };
    auto started = std::chrono::steady_clock::now();
    auto response = fetcher.getRange("http://127.0.0.1:" + std::to_string(port) + "/a", 0, 100, stop);
    double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    failed = !response.error.empty();
    server.join();
    close(listener);
    return took;
}

static bool has(const std::string& request, const char* text)
{
    return request.find(text) != std::string::npos;
}

int main()
{
    signal(SIGPIPE, SIG_IGN);
    CurlFetcher::setLog([](const std::string&) { });

    // Another host name on the same machine is another origin: the token stays home, Accept goes.
    {
        auto seen = run("http://localhost:%d/b", true);
        CHECK(seen.status == 200);
        CHECK(has(seen.first, "X-Emby-Token: secret-token"));
        CHECK(!has(seen.second, "X-Emby-Token"));
        CHECK(!has(seen.second, "secret-token"));
        CHECK(has(seen.second, "Accept: */*"));
    }
    // The same origin keeps the list, whether the Location is absolute or relative.
    {
        auto seen = run("http://127.0.0.1:%d/b", true);
        CHECK(seen.status == 200);
        CHECK(has(seen.second, "X-Emby-Token: secret-token"));
        seen = run("/b", true);
        CHECK(seen.status == 200);
        CHECK(has(seen.second, "X-Emby-Token: secret-token"));
        CHECK(seen.answered == "http://127.0.0.1:" + std::to_string(seen.port) + "/b");
    }
    // With the switch off the list follows the redirect as it did before.
    {
        auto seen = run("http://localhost:%d/b", false);
        CHECK(seen.status == 200);
        CHECK(has(seen.second, "X-Emby-Token: secret-token"));
    }

    // The range fetcher sends the headers, trims them the same way, and stops at the overall time.
    {
        auto seen = run("http://localhost:%d/b", true, true);
        CHECK(has(seen.first, "X-Emby-Token: secret-token"));
        CHECK(!has(seen.second, "secret-token"));
        CHECK(has(seen.second, "Accept: */*"));
        seen = run("/b", true, true);
        CHECK(has(seen.second, "X-Emby-Token: secret-token"));
        bool failed = false;
        double took = stalled(failed);
        CHECK(failed && took < 2.5);
    }

    if (failures)
        return 1;
    std::printf("curl-redirect-test: ok\n");
    return 0;
}
