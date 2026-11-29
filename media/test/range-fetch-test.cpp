// Checks CurlRangeFetcher and VodReader's file reading against an HTTP server on 127.0.0.1, run
// here, that serves a file eight ways: honoring Range, ignoring it with the whole file, ignoring it
// with no length said, cutting an answer off partway, a range that starts early or late, slowly,
// and not at all.
//
//   range-fetch-test <file.mp4>
//
// file.mp4 is a progressive MP4 with H.264 and AAC, moov in front.

#include "CurlRangeFetcher.h"
#include "Retry.h"
#include "VodReader.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

bool sendAll(int socket, const void* data, size_t size)
{
    auto* bytes = static_cast<const char*>(data);
    while (size) {
        ssize_t sent = send(socket, bytes, size, 0);
        if (sent <= 0)
            return false;
        bytes += sent;
        size -= static_cast<size_t>(sent);
    }
    return true;
}

// /file honors Range, /whole sends the whole file whatever it asked, /nolength does too with no
// Content-Length and closes after it, /short says it sends the range and closes halfway, /early
// and /late answer a range that starts 1000 bytes before or after the one asked for, /slow sends
// 8 KB every 50 ms, and anything else is a 404 with a body.
class Server {
public:
    explicit Server(const std::vector<uint8_t>& file)
        : m_file(file)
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
        listen(m_listener, 8);
        m_acceptor = std::thread([this] { acceptLoop(); });
    }

    ~Server()
    {
        m_stop = true;
        shutdown(m_listener, SHUT_RDWR);
        close(m_listener);
        m_acceptor.join();
        for (auto& connection : m_connections)
            connection.join();
    }

    std::string url(const char* path) const { return "http://127.0.0.1:" + std::to_string(m_port) + path; }
    unsigned connections() const { return m_accepted; }

private:
    void acceptLoop()
    {
        while (!m_stop) {
            int connection = accept(m_listener, nullptr, nullptr);
            if (connection < 0)
                return;
            ++m_accepted;
            m_connections.emplace_back([this, connection] { serve(connection); });
        }
    }

    void serve(int connection)
    {
        std::string pending;
        char buffer[4096];
        while (true) {
            size_t end;
            while ((end = pending.find("\r\n\r\n")) == std::string::npos) {
                ssize_t got = recv(connection, buffer, sizeof(buffer), 0);
                if (got <= 0) {
                    close(connection);
                    return;
                }
                pending.append(buffer, static_cast<size_t>(got));
            }
            std::string request = pending.substr(0, end);
            pending.erase(0, end + 4);
            if (!answer(connection, request)) {
                close(connection);
                return;
            }
        }
    }

    // False to close the connection.
    bool answer(int connection, const std::string& request)
    {
        std::string path = request.substr(4, request.find(' ', 4) - 4);
        int64_t first = -1;
        int64_t last = -1;
        size_t range = request.find("\r\nRange: bytes=");
        if (range == std::string::npos)
            range = request.find("\r\nrange: bytes=");
        if (range != std::string::npos)
            sscanf(request.c_str() + range + 15, "%lld-%lld", reinterpret_cast<long long*>(&first), reinterpret_cast<long long*>(&last));
        int64_t size = static_cast<int64_t>(m_file.size());
        char header[512];
        if (path == "/early")
            first = std::max<int64_t>(first - 1000, 0);
        else if (path == "/late")
            first += 1000;
        if (path == "/file" || path == "/short" || path == "/early" || path == "/late" || path == "/slow") {
            if (first < 0) {
                first = 0;
                last = size - 1;
            }
            if (first >= size) {
                snprintf(header, sizeof(header), "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */%lld\r\n"
                    "Content-Length: 0\r\n\r\n", static_cast<long long>(size));
                return sendAll(connection, header, strlen(header));
            }
            last = std::min(last < 0 ? size - 1 : last, size - 1);
            int64_t length = last - first + 1;
            snprintf(header, sizeof(header), "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes %lld-%lld/%lld\r\n"
                "Content-Length: %lld\r\nContent-Type: video/mp4\r\n\r\n", static_cast<long long>(first), static_cast<long long>(last),
                static_cast<long long>(size), static_cast<long long>(length));
            if (!sendAll(connection, header, strlen(header)))
                return false;
            if (path == "/short") {
                sendAll(connection, m_file.data() + first, static_cast<size_t>(length / 2));
                return false;
            }
            if (path == "/slow") {
                for (int64_t at = first; at <= last; at += 8192) {
                    if (!sendAll(connection, m_file.data() + at, static_cast<size_t>(std::min<int64_t>(8192, last + 1 - at))))
                        return false;
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
                return true;
            }
            return sendAll(connection, m_file.data() + first, static_cast<size_t>(length));
        }
        if (path == "/whole") {
            snprintf(header, sizeof(header), "HTTP/1.1 200 OK\r\nContent-Length: %lld\r\nContent-Type: video/mp4\r\n\r\n",
                static_cast<long long>(size));
            // A client that stops reading partway closes, which ends the send.
            return sendAll(connection, header, strlen(header)) && sendAll(connection, m_file.data(), m_file.size());
        }
        if (path == "/nolength") {
            snprintf(header, sizeof(header), "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: audio/mp4\r\n\r\n");
            sendAll(connection, header, strlen(header));
            sendAll(connection, m_file.data(), m_file.size());
            return false;
        }
        const char body[] = "{\"error\":\"no such file\"}";
        snprintf(header, sizeof(header), "HTTP/1.1 404 Not Found\r\nContent-Length: %zu\r\nContent-Type: application/json\r\n\r\n%s",
            strlen(body), body);
        return sendAll(connection, header, strlen(header));
    }

    const std::vector<uint8_t>& m_file;
    int m_listener { -1 };
    int m_port { 0 };
    std::atomic<bool> m_stop { false };
    std::atomic<unsigned> m_accepted { 0 };
    std::thread m_acceptor;
    std::vector<std::thread> m_connections;
};

// Nothing answers the next fails requests, and the rest go on to fetcher.
class FlakyFetcher final : public Media::RangeFetcher {
public:
    FlakyFetcher(Media::RangeFetcher& fetcher, int fails)
        : m_fetcher(fetcher)
        , m_fails(fails)
    {
    }

    Media::RangeResponse getRange(const std::string& url, int64_t offset, size_t length, const std::atomic<bool>& stop) override
    {
        if (m_fails > 0)
            return noAnswer();
        return m_fetcher.getRange(url, offset, length, stop);
    }

    Media::RangeResponse getRangeOrWhole(const std::string& url, int64_t offset, size_t length, size_t wholeMost,
        const std::atomic<bool>& stop) override
    {
        if (m_fails > 0)
            return noAnswer();
        return m_fetcher.getRangeOrWhole(url, offset, length, wholeMost, stop);
    }

private:
    Media::RangeResponse noAnswer()
    {
        --m_fails;
        Media::RangeResponse response;
        response.error = "Couldn't connect to server";
        return response;
    }

    Media::RangeFetcher& m_fetcher;
    int m_fails;
};

bool same(const Media::RangeResponse& response, const std::vector<uint8_t>& file, int64_t offset, size_t length)
{
    return response.body.size() == length && std::equal(response.body.begin(), response.body.end(), file.begin() + offset);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s <file.mp4>\n", argv[0]);
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<uint8_t> file { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    if (file.size() < 100000) {
        fprintf(stderr, "%s is missing or too small\n", argv[1]);
        return 2;
    }
    // A client that stops reading a whole file partway closes on the server's send.
    signal(SIGPIPE, SIG_IGN);
    // The server is right here, so no proxy.
    for (const char* name : { "ALL_PROXY", "all_proxy", "http_proxy", "HTTP_PROXY" })
        unsetenv(name);

    Server server(file);
    Media::CurlRangeFetcher fetcher({ });
    std::atomic<bool> stop { false };
    int64_t size = static_cast<int64_t>(file.size());

    auto response = fetcher.getRange(server.url("/file"), 1000, 5000, stop);
    printf("range 1000+5000: %d, %zu bytes, file %lld bytes\n", response.status, response.body.size(), static_cast<long long>(response.fileSize));
    check(response.status == 206 && same(response, file, 1000, 5000), "a range comes back as asked");
    check(response.fileSize == size, "the answer says how big the file is");
    unsigned connections = server.connections();
    response = fetcher.getRange(server.url("/file"), 20000, 3000, stop);
    check(response.status == 206 && same(response, file, 20000, 3000), "a second range comes back as asked");
    printf("second range: %s connection\n", response.newConnection ? "a new" : "the same");
    check(!response.newConnection && server.connections() == connections, "the second range goes on the same connection");

    response = fetcher.getRange(server.url("/file"), size - 100, 5000, stop);
    printf("range over the end: %d, %zu bytes\n", response.status, response.body.size());
    check(response.status == 206 && same(response, file, size - 100, 100), "a range over the end gets what's there");
    response = fetcher.getRange(server.url("/file"), size + 10, 10, stop);
    printf("range past the end: %d\n", response.status);
    check(response.status == 416, "a range past the end is a 416");

    response = fetcher.getRange(server.url("/whole"), 1000, 5000, stop);
    printf("server ignoring Range: %d, %zu bytes, file %lld bytes, %s\n", response.status, response.body.size(),
        static_cast<long long>(response.fileSize), response.error.empty() ? "no error" : response.error.c_str());
    check(response.status == 200 && same(response, file, 1000, 5000) && response.error.empty(), "a whole file gets cut to the range");
    check(response.fileSize == size, "a whole file's length is the file's size");

    // A whole file kept whole, with and without its length said, and one longer than that gets cut
    // to the range the same as above.
    Media::RangeFetcher::Counts before = fetcher.counts();
    response = fetcher.getRangeOrWhole(server.url("/nolength"), 1000, 5000, file.size(), stop);
    printf("no length, kept whole: %d, %zu bytes, file %lld bytes, %lld in, whole %d, %s\n", response.status, response.body.size(),
        static_cast<long long>(response.fileSize), static_cast<long long>(response.received), response.whole,
        response.error.empty() ? "no error" : response.error.c_str());
    check(response.whole && same(response, file, 0, file.size()) && response.fileSize == size && response.error.empty(),
        "a whole file with no length is kept whole");
    check(fetcher.counts().requests == before.requests + 1 && fetcher.counts().received - before.received == size,
        "the fetcher counts the request and its bytes");
    response = fetcher.getRangeOrWhole(server.url("/whole"), 1000, 5000, file.size(), stop);
    check(response.whole && same(response, file, 0, file.size()), "a whole file with its length is kept whole");
    response = fetcher.getRangeOrWhole(server.url("/nolength"), 1000, 5000, file.size() - 1, stop);
    printf("no length, too long to keep: %d, %zu bytes, whole %d\n", response.status, response.body.size(), response.whole);
    check(!response.whole && response.status == 200 && same(response, file, 1000, 5000) && response.error.empty(),
        "a whole file longer than wholeMost gets cut to the range");
    response = fetcher.getRangeOrWhole(server.url("/whole"), 1000, 5000, file.size() - 1, stop);
    check(!response.whole && response.status == 200 && same(response, file, 1000, 5000), "a known length over wholeMost gets the range");
    connections = server.connections();
    response = fetcher.getRange(server.url("/file"), 20000, 3000, stop);
    printf("after a cut: %s connection\n", response.newConnection ? "a new" : "the same");
    check(response.status == 206 && same(response, file, 20000, 3000) && server.connections() == connections + 1,
        "the request after a cut answer goes on a new connection");

    response = fetcher.getRange(server.url("/short"), 0, 40000, stop);
    printf("cut off: %d, %zu bytes, error \"%s\"\n", response.status, response.body.size(), response.error.c_str());
    check(response.status == 206 && same(response, file, 0, 20000), "what came before the cut is kept");
    check(!response.error.empty(), "a cut answer says so");

    response = fetcher.getRange(server.url("/early"), 5000, 3000, stop);
    printf("range that starts early: %d, %zu bytes\n", response.status, response.body.size());
    check(response.status == 206 && same(response, file, 5000, 3000) && response.error.empty(), "a range that starts early gets skipped to the offset");
    response = fetcher.getRange(server.url("/late"), 5000, 3000, stop);
    printf("range that starts late: %d, %zu bytes, error \"%s\"\n", response.status, response.body.size(), response.error.c_str());
    check(response.body.empty() && !response.error.empty(), "a range that starts late isn't taken");

    // A stop partway through a body, which leaves that connection unusable, then a range as usual.
    std::thread stopper([&stop] {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        stop = true;
    });
    response = fetcher.getRange(server.url("/slow"), 30000, 200000, stop);
    stopper.join();
    printf("stopped partway: %d, %zu bytes, error \"%s\"\n", response.status, response.body.size(), response.error.c_str());
    check(!response.error.empty() && response.body.size() < 200000, "a stop partway through a body ends it");
    stop = false;
    response = fetcher.getRange(server.url("/file"), 40000, 5000, stop);
    printf("after the stop: %d, %zu bytes, %s connection\n", response.status, response.body.size(), response.newConnection ? "a new" : "the same");
    check(response.status == 206 && same(response, file, 40000, 5000) && response.error.empty(), "the range after a stop comes back as asked");

    response = fetcher.getRange(server.url("/missing"), 0, 100, stop);
    std::string body(response.body.begin(), response.body.end());
    printf("missing: %d, \"%s\"\n", response.status, body.c_str());
    check(response.status == 404 && body.find("no such file") != std::string::npos, "a 404 keeps its body");

    stop = true;
    response = fetcher.getRange(server.url("/file"), 0, 100000, stop);
    printf("stopped: %d, \"%s\"\n", response.status, response.error.c_str());
    check(!response.error.empty(), "stop ends a request");
    stop = false;

    // The whole file through VodReader: every unit, then a seek.
    unsigned video = 0;
    unsigned audio = 0;
    unsigned keyframes = 0;
    double first = 1e9;
    double last = -1e9;
    std::vector<Media::VodReader::Unit> afterSeek;
    bool seeking = false;
    Media::VodReader reader([&](Media::VodReader::Unit&& unit) {
        if (seeking) {
            afterSeek.push_back(std::move(unit));
            return;
        }
        (unit.video ? video : audio)++;
        keyframes += unit.video && unit.keyframe;
        first = std::min(first, unit.time);
        last = std::max(last, unit.time + unit.duration);
    });
    bool opened = reader.openFile(fetcher, server.url("/file"), stop);
    while (opened && reader.next()) { }
    printf("VodReader: %u video units (%u keyframes), %u audio, %.3f s to %.3f s, header says %.3f s, start %.3f s, %u requests\n",
        video, keyframes, audio, first, last, reader.duration(), reader.start(), reader.requests());
    check(opened && reader.error().empty(), "the file opens and reads to its end");
    check(video > 250 && audio > 400 && keyframes >= 5, "units from both tracks");
    check(std::fabs(reader.duration() - (last - first)) < 0.1, "the header's duration matches the units");
    seeking = true;
    double target = reader.start() + 5;
    bool sought = reader.seek(target);
    auto isVideo = [](const Media::VodReader::Unit& unit) { return unit.video; };
    // Audio can come first, as far as the file's interleaving puts it.
    while (sought && std::none_of(afterSeek.begin(), afterSeek.end(), isVideo) && afterSeek.size() < 2000 && reader.next()) { }
    auto firstVideo = std::find_if(afterSeek.begin(), afterSeek.end(), isVideo);
    printf("seek to %.3f: first video unit at %.3f after %zu units, %s\n", target, firstVideo == afterSeek.end() ? -1 : firstVideo->time,
        afterSeek.size(),
        firstVideo != afterSeek.end() && firstVideo->keyframe ? "a keyframe" : "not a keyframe");
    check(sought && firstVideo != afterSeek.end() && firstVideo->keyframe && firstVideo->time <= target + 0.001
            && firstVideo->time > target - 2.1,
        "a seek lands on the keyframe at or before the time");

    // A server that ignores Range and says no length: one request serves the open, every read, the
    // end and a seek.
    unsigned wholeUnits = 0;
    Media::VodReader whole([&](Media::VodReader::Unit&&) { ++wholeUnits; });
    before = fetcher.counts();
    bool openedWhole = whole.openFile(fetcher, server.url("/nolength"), stop);
    while (openedWhole && whole.next()) { }
    unsigned toTheEnd = wholeUnits;
    bool soughtWhole = whole.seek(whole.start() + 5) && whole.next();
    Media::RangeFetcher::Counts after = fetcher.counts();
    printf("VodReader, Range ignored with no length: %u units, %u requests, %lld bytes in, kept whole %d, seek %d, %s\n", toTheEnd,
        whole.requests(), static_cast<long long>(after.received - before.received), whole.keptWhole(), soughtWhole, whole.streams().c_str());
    check(openedWhole && whole.error().empty() && toTheEnd == video + audio, "the file reads to its end from one whole answer");
    check(whole.rangeIgnored() && whole.keptWhole() && soughtWhole, "the file is kept whole and seeks in it");
    check(after.requests - before.requests == 1 && after.received - before.received == size, "the file comes down once");
    check(whole.streams().find("video h264") != std::string::npos && whole.streams().find("audio aac") != std::string::npos,
        "the streams are named for the log");

    Media::VodReader missing([](Media::VodReader::Unit&&) { });
    bool openedMissing = missing.openFile(fetcher, server.url("/missing"), stop);
    printf("VodReader on a missing file: %s, status %d\n", openedMissing ? "opened" : "failed", missing.failure().status);
    check(!openedMissing && missing.failure().status == 404, "a missing file fails with its status");

    // A file nothing answers twice: with seconds buffered the waits climb, with none they don't,
    // and three times with the link back after the last gets one more try.
    auto openFlaky = [&](int fails, double ahead, std::vector<std::string>& notes) {
        FlakyFetcher flaky(fetcher, fails);
        Media::VodReader::Retries retries;
        retries.ahead = [ahead] { return ahead; };
        retries.retrying = [&](int failed, double wait, double buffered, bool linkBack) {
            notes.push_back(Media::retryNote("file", failed, wait, buffered, linkBack));
        };
        Media::VodReader flakyReader([](Media::VodReader::Unit&&) { });
        return flakyReader.openFile(flaky, server.url("/file"), stop, retries);
    };
    std::vector<std::string> buffered;
    bool openedBuffered = openFlaky(2, 10, buffered);
    check(openedBuffered && buffered.size() == 2 && buffered[0] == "file try 2 in 0.5 s, 10.0 s buffered"
            && buffered[1] == "file try 3 in 2.0 s, 10.0 s buffered",
        "no answer twice with 10 s buffered: 0.5 s, then 2 s, then it opens");
    std::vector<std::string> empty;
    bool openedEmpty = openFlaky(2, 0, empty);
    check(openedEmpty && empty.size() == 2 && empty[1] == "file try 3 in 0.5 s, 0.0 s buffered", "with nothing buffered, 0.5 s twice");
    int checks = 0;
    Media::setLinkCheck([&] {
        ++checks;
        return Media::Link::Back;
    });
    std::vector<std::string> back;
    bool openedBack = openFlaky(3, 0, back);
    Media::setLinkCheck(nullptr);
    check(openedBack && checks == 1 && back.size() == 3 && back[2] == "file once more, the network link came back",
        "no answer three times and the link comes back: one more try, and it opens");
    std::vector<std::string> down;
    bool openedDown = openFlaky(3, 0, down);
    check(!openedDown && down.size() == 2, "with no link check, three tries and it fails");

    if (failures) {
        printf("%d checks failed\n", failures);
        return 1;
    }
    printf("all range checks passed\n");
    return 0;
}
