// Mac checks of CurlFetcher's body limit and total time, against a server on the loopback that
// streams past the limit, trickles, or answers whole, and of the proxy a request takes, with the
// server standing in for the app's proxy.
#include "CurlFetcher.h"

#include "ConsoleProxy.h"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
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

enum class Mode { Whole, Endless, Trickle, Post, Cut };

static const char* const kPostBody = "{\"context\":{}}";
// What the server got last.
static std::string received;

// Answers one request with 200 and a body the mode says, then closes.
static void serve(int listener, Mode mode)
{
    int client = accept(listener, nullptr, nullptr);
    if (client < 0)
        return;
    // The whole request, which a POST can send in more than one piece.
    char request[2048];
    received.clear();
    for (int reads = 0; reads < 10 && received.find(kPostBody) == std::string::npos; ++reads) {
        ssize_t got = recv(client, request, sizeof(request), 0);
        if (got <= 0)
            break;
        received.append(request, static_cast<size_t>(got));
        if (mode != Mode::Post)
            break;
    }
    std::string head = "HTTP/1.1 200 OK\r\nConnection: close\r\n";
    if (mode == Mode::Whole || mode == Mode::Post || mode == Mode::Cut)
        head += "Content-Length: 1000\r\n";
    head += "\r\n";
    send(client, head.data(), head.size(), 0);
    char chunk[4096];
    std::fill(chunk, chunk + sizeof(chunk), 'x');
    if (mode == Mode::Whole || mode == Mode::Post) {
        send(client, chunk, 1000, 0);
    } else if (mode == Mode::Cut) {
        // Says 1000 and closes after 400.
        send(client, chunk, 400, 0);
    } else if (mode == Mode::Endless) {
        // Until the client hangs up.
        while (send(client, chunk, sizeof(chunk), 0) > 0) { }
    } else {
        // One byte every 100 ms until the client hangs up, never a long enough pause to stall.
        while (send(client, chunk, 1, 0) > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    close(client);
}

struct Result {
    Response response;
    double seconds { 0 };
};

// login, when given, makes the server the app's proxy with that user and password, and the request
// goes to a name that only the proxy could reach.
static Result fetch(Mode mode, CurlFetcher::Options options, const Limits* limits = nullptr, const char* login = nullptr)
{
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address { };
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    listen(listener, 1);
    socklen_t length = sizeof(address);
    getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length);
    std::thread server(serve, listener, mode);
    std::atomic<bool> stop { false };
    CurlFetcher fetcher(std::move(options));
    auto start = std::chrono::steady_clock::now();
    Result result;
    std::string url = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/favicon.ico";
    if (login) {
        CurlFetcher::setAppProxy("http://" + std::string(login) + "127.0.0.1:" + std::to_string(ntohs(address.sin_port)), false);
        url = "http://media.invalid/favicon.ico";
    }
    result.response = mode == Mode::Post ? fetcher.post(url, kPostBody, stop) : limits ? fetcher.getLimited(url, *limits, stop) : fetcher.get(url, stop);
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (login)
        CurlFetcher::setAppProxy({ }, true);
    server.join();
    close(listener);
    return result;
}

int main()
{
    // The server writes to a client that hangs up.
    signal(SIGPIPE, SIG_IGN);
    // No limits: the whole body comes in.
    {
        auto got = fetch(Mode::Whole, { });
        CHECK(got.response.status == 200);
        CHECK(got.response.body.size() == 1000);
        CHECK(got.response.error.empty());
        CHECK(got.response.complete && got.response.ok());
    }
    // A 200 that closes before its Content-Length isn't ok.
    {
        auto got = fetch(Mode::Cut, { });
        CHECK(got.response.status == 200);
        CHECK(!got.response.complete);
        CHECK(!got.response.ok());
        CHECK(!got.response.error.empty());
        CHECK(!got.response.overLimit);
        // A whole-body reader takes it as no answer, which is tried again.
        failCutShort(got.response);
        CHECK(got.response.status == 0 && got.response.body.empty() && mayPass(got.response.status));
    }
    // Under both limits, the same.
    {
        CurlFetcher::Options options;
        options.maxBody = 4096;
        options.totalSeconds = 5;
        auto got = fetch(Mode::Whole, options);
        CHECK(got.response.body.size() == 1000);
        CHECK(got.response.error.empty());
    }
    // A body with no end stops at the limit, with an error and no body.
    {
        CurlFetcher::Options options;
        options.maxBody = 64 * 1024;
        options.totalSeconds = 20;
        auto got = fetch(Mode::Endless, options);
        CHECK(!got.response.error.empty());
        CHECK(got.response.body.empty());
        CHECK(got.seconds < 10);
    }
    // A trickle that never stalls stops at the total time, with an error and no body.
    {
        CurlFetcher::Options options;
        options.stallSeconds = 30;
        options.totalSeconds = 1;
        auto got = fetch(Mode::Trickle, options);
        CHECK(!got.response.error.empty());
        CHECK(got.response.body.empty());
        CHECK(got.seconds >= 0.9 && got.seconds < 5);
    }
    // A request's own limits stop it the same way when the options set none.
    {
        Limits limits;
        limits.maxBody = 64 * 1024;
        auto got = fetch(Mode::Endless, { }, &limits);
        CHECK(got.response.error == "body over the limit");
        CHECK(got.response.body.empty());
        CHECK(got.seconds < 10);
        // It keeps its 200, which isn't tried again.
        CHECK(got.response.overLimit && !got.response.complete);
        failCutShort(got.response);
        CHECK(got.response.status == 200 && !got.response.ok() && !mayPass(got.response.status));
    }
    {
        CurlFetcher::Options options;
        options.stallSeconds = 30;
        Limits limits;
        limits.totalSeconds = 1;
        auto got = fetch(Mode::Trickle, options, &limits);
        CHECK(!got.response.error.empty());
        CHECK(got.response.body.empty());
        CHECK(got.seconds >= 0.9 && got.seconds < 5);
        // A request out of time may come the next time.
        CHECK(!got.response.overLimit);
        failCutShort(got.response);
        CHECK(got.response.status == 0 && mayPass(got.response.status));
    }
    // The tighter of the options' limit and the request's applies.
    {
        CurlFetcher::Options options;
        options.maxBody = 512;
        Limits limits;
        limits.maxBody = 4096;
        auto got = fetch(Mode::Whole, options, &limits);
        CHECK(got.response.error == "body over the limit");
        options.maxBody = 4096;
        limits.maxBody = 512;
        got = fetch(Mode::Whole, options, &limits);
        CHECK(got.response.error == "body over the limit");
        limits.maxBody = 2048;
        got = fetch(Mode::Whole, options, &limits);
        CHECK(got.response.error.empty() && got.response.body.size() == 1000);
    }
    // A POST sends its body and the options' headers.
    {
        CurlFetcher::Options options;
        options.headers = { "Content-Type: application/json", "X-YouTube-Client-Name: 101" };
        auto got = fetch(Mode::Post, options);
        CHECK(got.response.status == 200);
        CHECK(got.response.body.size() == 1000);
        CHECK(received.rfind("POST /favicon.ico HTTP/1.1\r\n", 0) == 0);
        CHECK(received.find("\r\nContent-Type: application/json\r\n") != std::string::npos);
        CHECK(received.find("\r\nX-YouTube-Client-Name: 101\r\n") != std::string::npos);
        CHECK(received.size() > strlen(kPostBody) && received.compare(received.size() - strlen(kPostBody), std::string::npos, kPostBody) == 0);
    }
    // A GET after it on another fetcher is a GET.
    {
        auto got = fetch(Mode::Whole, { });
        CHECK(received.rfind("GET /favicon.ico", 0) == 0);
        CHECK(got.response.status == 200);
    }
    // A request that names no proxy goes through the app's, with its login, and the log never
    // shows the password.
    {
        std::string lines;
        CurlFetcher::setLog([&](const std::string& line) { lines += line + "\n"; });
        auto got = fetch(Mode::Whole, { }, nullptr, "user:made-up-secret@");
        CurlFetcher::setLog({ });
        CHECK(got.response.status == 200);
        CHECK(received.rfind("GET http://media.invalid/favicon.ico HTTP/1.1\r\n", 0) == 0);
        CHECK(received.find("\r\nProxy-Authorization: Basic ") != std::string::npos);
        CHECK(lines.find("the app's proxy") != std::string::npos);
        CHECK(lines.find("made-up-secret") == std::string::npos);
    }
    // After it, requests go direct again.
    {
        auto got = fetch(Mode::Whole, { });
        CHECK(received.rfind("GET /favicon.ico", 0) == 0);
    }
    // Which proxy a request takes: its own, else the app's, else the console's, kept off the local
    // network; none when the caller turned the console's off or the app chose none.
    {
        const char* noProxy = nullptr;
        Biscotti::Net::setConsoleProxySource([] { return Biscotti::Net::ConsoleProxy { true, "console.example", 8080 }; });
        CHECK(CurlFetcher::requestProxy("http://own.example:1", true, noProxy) == "http://own.example:1" && !noProxy);
        CHECK(CurlFetcher::requestProxy({ }, true, noProxy) == "http://console.example:8080" && noProxy);
        CHECK(CurlFetcher::requestProxy({ }, false, noProxy).empty() && !noProxy);
        CurlFetcher::setAppProxy("http://app.example:3128", false);
        CHECK(CurlFetcher::requestProxy({ }, true, noProxy) == "http://app.example:3128" && !noProxy);
        CHECK(CurlFetcher::requestProxy("http://own.example:1", true, noProxy) == "http://own.example:1");
        CurlFetcher::setAppProxy({ }, false);
        CHECK(CurlFetcher::requestProxy({ }, true, noProxy).empty() && !noProxy);
        CurlFetcher::setAppProxy({ }, true);
        CHECK(CurlFetcher::requestProxy({ }, true, noProxy) == "http://console.example:8080");
        Biscotti::Net::setConsoleProxySource({ });
    }
    if (failures) {
        std::printf("curl-fetcher-test: %d failed\n", failures);
        return 1;
    }
    std::printf("curl-fetcher-test: ok\n");
    return 0;
}
