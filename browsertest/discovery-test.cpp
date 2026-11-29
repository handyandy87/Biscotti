// Mac and CI checks for Discovery: the run loop against a fake socket and clock (answers, dedupe,
// caps, malformed and oversized answers, timeouts, the network going away, no socket), Service's
// refusals and stop, and a loopback run where a responder on 127.0.0.1 answers the probe through
// real sockets.
//
//   make discovery-test

#include "Discovery.h"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdio>
#include <memory>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace Biscotti::Discovery;

static int failures;

static bool check(bool ok, const char* name, const std::string& detail = { })
{
    printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, detail.empty() ? "" : ": ", detail.c_str());
    if (!ok)
        ++failures;
    return ok;
}

static constexpr const char* kProbe = "Who is JellyfinServer?";
static constexpr uint16_t kPort = 7359;
static const std::string kJellyfin
    = "{\"Address\":\"http://192.168.1.205:8096\",\"Id\":\"0123456789abcdef0123456789abcdef\",\"Name\":\"Litefin Test\",\"EndpointAddress\":null}";
static constexpr uint32_t kServer = 0xc0a801cd; // 192.168.1.205
static constexpr uint32_t kConsole = 0xc0a80114; // 192.168.1.20

// What the fake socket and network do, and what they saw. Shared, since Service moves the platform
// onto its thread.
struct Script {
    struct Datagram {
        // Arrives this many ms after the first probe, again after each later probe when echo is set.
        uint64_t after { 0 };
        uint32_t from { kServer };
        uint16_t port { kPort };
        std::string data;
        bool echo { false };
    };
    std::vector<Datagram> datagrams;
    Network network { true, kConsole, 0xffffff00 };
    bool openFails { false };
    // From this many ms on, network() says down.
    uint64_t networkDownAt { UINT64_MAX };
    // From this many ms on, receive() fails.
    uint64_t receiveFailsAt { UINT64_MAX };

    uint64_t now { 1000 };
    uint64_t started { 1000 };
    unsigned sockets { 0 };
    unsigned closed { 0 };
    std::vector<std::pair<uint32_t, uint16_t>> sent;
    std::vector<std::string> probes;
    // Arrival times still to deliver, each paired with its datagram.
    std::vector<std::pair<uint64_t, size_t>> pending;
};

class FakeSocket final : public Socket {
public:
    explicit FakeSocket(std::shared_ptr<Script> script)
        : m_script(std::move(script))
    {
    }

    bool open() override
    {
        if (m_script->openFails)
            return false;
        ++m_script->sockets;
        m_open = true;
        return true;
    }

    bool send(uint32_t address, uint16_t port, const std::string& bytes) override
    {
        auto& script = *m_script;
        script.sent.push_back({ address, port });
        script.probes.push_back(bytes);
        // One round of answers per round of sends, queued on the first destination.
        if (address == 0xffffffff) {
            bool first = !m_rounds++;
            for (size_t i = 0; i < script.datagrams.size(); ++i) {
                if (first || script.datagrams[i].echo)
                    script.pending.push_back({ script.now + script.datagrams[i].after, i });
            }
        }
        return true;
    }

    Receive receive(unsigned timeoutMs, size_t capacity, std::string& data, uint32_t& address, uint16_t& port) override
    {
        auto& script = *m_script;
        if (script.now - script.started >= script.receiveFailsAt)
            return Receive::Failed;
        uint64_t until = script.now + timeoutMs;
        auto next = script.pending.end();
        for (auto it = script.pending.begin(); it != script.pending.end(); ++it) {
            if (it->first <= until && (next == script.pending.end() || it->first < next->first))
                next = it;
        }
        if (next == script.pending.end()) {
            script.now = until;
            return Receive::Nothing;
        }
        script.now = std::max(script.now, next->first);
        auto& datagram = script.datagrams[next->second];
        script.pending.erase(next);
        data = datagram.data.substr(0, capacity);
        address = datagram.from;
        port = datagram.port;
        return Receive::Datagram;
    }

    void close() override
    {
        if (m_open)
            ++m_script->closed;
        m_open = false;
    }

private:
    std::shared_ptr<Script> m_script;
    bool m_open { false };
    unsigned m_rounds { 0 };
};

class FakePlatform final : public Platform {
public:
    explicit FakePlatform(std::shared_ptr<Script> script)
        : m_script(std::move(script))
    {
    }

    Network network() override
    {
        if (m_script->now - m_script->started >= m_script->networkDownAt)
            return { };
        return m_script->network;
    }
    std::unique_ptr<Socket> socket() override { return std::make_unique<FakeSocket>(m_script); }
    uint64_t nowMs() override { return m_script->now; }

private:
    std::shared_ptr<Script> m_script;
};

struct Outcome {
    std::vector<Event> answers;
    std::vector<Event> ends;
    std::shared_ptr<Script> script;
};

static Request jellyfin(unsigned timeoutMs = 3000, unsigned intervalMs = 1000)
{
    Request request;
    request.protocol = "udp-json";
    request.port = kPort;
    request.probe = kProbe;
    request.timeoutMs = timeoutMs;
    request.intervalMs = intervalMs;
    return request;
}

static Outcome runFake(std::shared_ptr<Script> script, const Request& request, const Limits& limits = { })
{
    Outcome outcome;
    outcome.script = script;
    FakePlatform platform(script);
    std::atomic<bool> stop { false };
    run(clamped(request, limits), limits, platform, stop, [&](Event&& event) {
        if (event.type == Event::Type::Answer)
            outcome.answers.push_back(std::move(event));
        else
            outcome.ends.push_back(std::move(event));
    });
    return outcome;
}

static std::shared_ptr<Script> answering(std::vector<std::string> answers)
{
    auto script = std::make_shared<Script>();
    uint64_t after = 5;
    for (auto& data : answers)
        script->datagrams.push_back({ after++, kServer, kPort, data, false });
    return script;
}

static bool endedWith(const Outcome& outcome, Event::Type type)
{
    return outcome.ends.size() == 1 && outcome.ends[0].type == type;
}

static void fakeRuns()
{
    // One Jellyfin server that answers every probe round on both broadcast addresses.
    {
        auto script = answering({ kJellyfin });
        script->datagrams[0].echo = true;
        script->datagrams.push_back(script->datagrams[0]);
        auto outcome = runFake(script, jellyfin());
        check(outcome.answers.size() == 1, "the same answer again and again is reported once", std::to_string(outcome.answers.size()));
        if (!outcome.answers.empty()) {
            auto& answer = outcome.answers[0];
            check(answer.address == "192.168.1.205" && answer.port == kPort && answer.data == kJellyfin, "the answer has address, port and data",
                answer.address + ":" + std::to_string(answer.port));
            check(answer.elapsedMs == 5, "the answer's time since the start", std::to_string(answer.elapsedMs));
        }
        check(endedWith(outcome, Event::Type::Done) && outcome.ends[0].answers == 1 && outcome.ends[0].elapsedMs == 3000,
            "the run ends with done at its timeout");
        bool destinations = script->sent.size() == 6 && script->sent[0].first == 0xffffffff && script->sent[1].first == 0xc0a801ff;
        for (auto& sent : script->sent)
            destinations = destinations && sent.second == kPort;
        check(destinations, "3 rounds a second apart to 255.255.255.255 and 192.168.1.255", std::to_string(script->sent.size()) + " sends");
        bool probes = !script->probes.empty();
        for (auto& probe : script->probes)
            probes = probes && probe == kProbe;
        check(probes, "every send is the probe as given");
        check(script->sockets == 1 && script->closed == 1, "one socket, closed at the end");
    }

    // The probe once.
    {
        auto script = answering({ kJellyfin });
        auto outcome = runFake(script, jellyfin(2000, 0));
        check(script->sent.size() == 2, "interval 0 sends one round", std::to_string(script->sent.size()));
    }

    // What dedupe keys on.
    {
        auto script = answering({ kJellyfin, kJellyfin, "{\"Name\":\"other\"}" });
        script->datagrams.push_back({ 9, kServer + 1, kPort, kJellyfin, false });
        script->datagrams.push_back({ 10, kServer, 40000, kJellyfin, false });
        auto outcome = runFake(script, jellyfin());
        check(outcome.answers.size() == 3, "dedupe is by address and data: same twice, other data, other address", std::to_string(outcome.answers.size()));
    }

    // The cap on answers ends the run early.
    {
        std::vector<std::string> answers;
        for (int i = 0; i < 40; ++i)
            answers.push_back("{\"n\":" + std::to_string(i) + "}");
        auto outcome = runFake(answering(answers), jellyfin());
        check(outcome.answers.size() == 32, "32 answers at most", std::to_string(outcome.answers.size()));
        check(endedWith(outcome, Event::Type::Done) && outcome.ends[0].elapsedMs < 1000, "the cap ends the run with done before its timeout",
            outcome.ends.empty() ? "no end" : std::to_string(outcome.ends[0].elapsedMs) + " ms");
    }

    // Sizes.
    {
        std::string fits = "\"" + std::string(1022, 'a') + "\"";
        std::string over = "\"" + std::string(1023, 'a') + "\"";
        std::string huge(70000, 'x');
        auto outcome = runFake(answering({ fits, over, huge }), jellyfin());
        check(outcome.answers.size() == 1 && outcome.answers[0].data.size() == 1024, "a 1024-byte answer is reported whole");
        check(endedWith(outcome, Event::Type::Done) && outcome.ends[0].dropped == 2, "1025 bytes and 70000 bytes are dropped, not cut",
            outcome.ends.empty() ? "" : std::to_string(outcome.ends[0].dropped));
    }

    // Malformed answers.
    {
        std::vector<std::string> bad = { "{\"Name\":", "{\"a\":1,}", "[1,2", "nope", "{\"a\":1} trailing", "{'a':1}", "\"bad \\q escape\"",
            "01", std::string(40, '[') + std::string(40, ']'), std::string("{\"a\":\"x\0y\"}", 11), "\xc3\x28", "\xed\xa0\x80" };
        auto outcome = runFake(answering(bad), jellyfin());
        check(outcome.answers.empty(), "udp-json reports no malformed JSON, binary or bad UTF-8", std::to_string(outcome.answers.size()));
        check(endedWith(outcome, Event::Type::Error) && outcome.ends[0].error == Error::Timeout && outcome.ends[0].dropped == bad.size(),
            "dropped answers alone end in timeout, with the count",
            outcome.ends.empty() ? "" : std::to_string(outcome.ends[0].dropped));

        auto request = jellyfin();
        request.protocol = "udp";
        outcome = runFake(answering({ "{\"Name\":", "plain text ok \xc3\xa9" }), request);
        check(outcome.answers.size() == 2, "udp reports any text, JSON or not", std::to_string(outcome.answers.size()));
    }

    // Timeouts.
    {
        auto outcome = runFake(std::make_shared<Script>(), jellyfin(1500));
        check(endedWith(outcome, Event::Type::Error) && outcome.ends[0].error == Error::Timeout && outcome.ends[0].elapsedMs == 1500,
            "nobody answering ends in timeout at timeoutMs", outcome.ends.empty() ? "" : std::to_string(outcome.ends[0].elapsedMs));
        check(outcome.script->closed == 1, "the socket is closed on timeout too");
        outcome = runFake(answering({ kJellyfin }), jellyfin(10, 1));
        check(endedWith(outcome, Event::Type::Done) && outcome.ends[0].elapsedMs == 500, "a timeout under 500 ms runs 500 ms");
        auto clampedRequest = clamped(jellyfin(100000, 1), Limits { });
        check(clampedRequest.timeoutMs == 15000 && clampedRequest.intervalMs == 250, "timeouts cap at 15 s and intervals start at 250 ms");
        clampedRequest = clamped(jellyfin(2000, 9000), Limits { });
        check(clampedRequest.intervalMs == 2000, "an interval past the timeout is the timeout");
    }

    // The network.
    {
        auto script = std::make_shared<Script>();
        script->network = { };
        auto outcome = runFake(script, jellyfin());
        check(endedWith(outcome, Event::Type::Error) && outcome.ends[0].error == Error::Network && script->sockets == 0,
            "no network: error network and no socket opened");

        script = answering({ kJellyfin });
        script->networkDownAt = 1500;
        outcome = runFake(script, jellyfin());
        check(outcome.answers.size() == 1 && endedWith(outcome, Event::Type::Error) && outcome.ends[0].error == Error::Network
                && outcome.ends[0].elapsedMs == 2000,
            "the network going away ends the run with error network at the next send");
        check(script->closed == 1, "the socket is closed when the network goes");

        script = answering({ kJellyfin });
        script->receiveFailsAt = 700;
        outcome = runFake(script, jellyfin());
        check(endedWith(outcome, Event::Type::Error) && outcome.ends[0].error == Error::Network && script->closed == 1,
            "a failed receive ends the run with error network");
    }

    // No socket.
    {
        auto script = std::make_shared<Script>();
        script->openFails = true;
        auto outcome = runFake(script, jellyfin());
        check(endedWith(outcome, Event::Type::Error) && outcome.ends[0].error == Error::Socket && script->sent.empty(),
            "no socket: error socket and nothing sent");
    }

    // Where a probe goes.
    {
        FakePlatform platform(std::make_shared<Script>());
        auto none = platform.destinations({ true, 0x0a000005, 0 });
        auto host = platform.destinations({ true, 0x0a000005, 0xffffffff });
        auto wide = platform.destinations({ true, 0x0a010203, 0xff000000 });
        check(none.size() == 1 && host.size() == 1 && wide.size() == 2 && wide[1] == 0x0affffff,
            "255.255.255.255, plus the subnet's broadcast when there's a netmask");
    }
}

static void jsonChecks()
{
    const char* good[] = { "{}", "[]", "0", "-1.5e+3", "\"\\u00e9\\n\"", " {\"a\":[true,false,null,{\"b\":\"c\"}]} ", "1e9" };
    bool ok = true;
    for (auto* text : good)
        ok = ok && isJSON(text);
    check(ok, "isJSON takes values of every kind");
    const char* bad[] = { "", "{", "}", "tru", "1.", ".5", "-", "\"\\u12\"", "[1 2]", "{\"a\" 1}", "\"\t\"", "+1", "1e" };
    ok = true;
    for (auto* text : bad)
        ok = ok && !isJSON(text);
    check(ok, "isJSON refuses broken ones");
    std::string deep(33, '[');
    deep += std::string(33, ']');
    std::string fine(32, '[');
    fine += "1" + std::string(32, ']');
    check(!isJSON(deep) && isJSON(fine), "nesting past 32 is refused");
}

// Takes the events until the run's done or error, up to waitMs.
static std::vector<Event> drain(Service& service, unsigned waitMs)
{
    std::vector<Event> events;
    auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
    while (std::chrono::steady_clock::now() < until) {
        for (auto& event : service.takeEvents())
            events.push_back(std::move(event));
        if (!events.empty() && events.back().type != Event::Type::Answer)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return events;
}

static void serviceChecks()
{
    auto script = answering({ kJellyfin });
    auto fake = [script] { return std::make_unique<FakePlatform>(script); };

    {
        Service closed({ }, { }, fake);
        check(closed.start(jellyfin()) == Refusal::Port, "with no ports allowed, every start is refused");
    }

    Service service({ kPort }, { }, fake);
    auto request = jellyfin();
    request.port = 7360;
    check(service.start(request) == Refusal::Port, "a port the app didn't allow is refused");
    request = jellyfin();
    request.protocol = "tcp";
    check(service.start(request) == Refusal::Protocol, "only udp and udp-json");
    request = jellyfin();
    request.probe.clear();
    check(service.start(request) == Refusal::Probe, "an empty probe is refused");
    request.probe = std::string(257, 'p');
    check(service.start(request) == Refusal::Probe, "a probe over 256 bytes is refused");
    request.probe = std::string(256, 'p');
    check(service.start(request) == Refusal::None && service.running(), "a 256-byte probe starts");
    service.stop();
    check(!service.running() && service.takeEvents().empty(), "stop() leaves nothing running and no events");

    check(service.start(jellyfin()) == Refusal::None, "starts again after a stop");
    auto events = drain(service, 2000);
    check(events.size() == 2 && events[0].type == Event::Type::Answer && events[1].type == Event::Type::Done,
        "a run on its thread posts the answer, then done", std::to_string(events.size()) + " events");
    check(!service.running(), "not running once done is taken");

    service.stop();
}

// A Service whose first platform, the one it reads the time from, has a clock of its own, so a test
// moves time without touching the runs' threads.
struct Budget {
    std::shared_ptr<Script> clock = std::make_shared<Script>();
    std::shared_ptr<Script> runs = answering({ kJellyfin });
    unsigned made { 0 };

    Service::PlatformFactory factory()
    {
        return [this]() -> std::unique_ptr<Platform> {
            return std::make_unique<FakePlatform>(made++ ? runs : clock);
        };
    }
};

static unsigned startsUntilRefused(Service& service)
{
    unsigned count = 0;
    while (service.start(jellyfin()) == Refusal::None && count < 100)
        ++count;
    return count;
}

static void budgetChecks()
{
    check(Limits().maxStarts == 6 && Limits().refillMs == 20000, "the default budget is 6 starts and one back per 20 s");

    Budget budget;
    Service service({ kPort }, { }, budget.factory());
    check(service.nextStartMs() == 0, "a new service can start");
    check(startsUntilRefused(service) == 6, "6 fast starts, then refused");
    check(service.start(jellyfin()) == Refusal::Starts, "the refusal says starts");
    check(service.nextStartMs() == 20000, "the next start is 20 s off", std::to_string(service.nextStartMs()));
    budget.clock->now += 5000;
    check(service.nextStartMs() == 15000, "the wait shrinks as time passes", std::to_string(service.nextStartMs()));
    check(service.start(jellyfin()) == Refusal::Starts, "still refused 5 s in");
    service.resetStarts();
    check(service.start(jellyfin()) == Refusal::Starts, "resetStarts() gives nothing back");
    budget.clock->now += 14999;
    check(service.start(jellyfin()) == Refusal::Starts, "still refused 1 ms before the interval");
    budget.clock->now += 1;
    check(service.nextStartMs() == 0, "one start is back after 20 s");
    check(service.start(jellyfin()) == Refusal::None, "and it starts");
    check(service.start(jellyfin()) == Refusal::Starts, "but only one");
    check(service.nextStartMs() == 20000, "the next one is another 20 s off", std::to_string(service.nextStartMs()));

    budget.clock->now += 40000;
    check(startsUntilRefused(service) == 2, "40 s gives two back");
    budget.clock->now += 1000000;
    check(startsUntilRefused(service) == 6, "a long wait fills the bucket and no more");
    service.stop();

    Budget fixed;
    Limits old;
    old.maxStarts = 16;
    old.refillMs = 0;
    Service fixedService({ kPort }, old, fixed.factory());
    check(startsUntilRefused(fixedService) == 16, "fixed: 16 starts, then refused");
    check(fixedService.nextStartMs() == UINT_MAX, "fixed: none come back");
    fixed.clock->now += 1000000;
    check(fixedService.start(jellyfin()) == Refusal::Starts, "fixed: time gives nothing back");
    fixedService.resetStarts();
    check(fixedService.start(jellyfin()) == Refusal::None, "fixed: resetStarts() gives the starts back");
    fixedService.stop();
}

// Answers each probe on a loopback port with an answer of its own, twice so dedupe shows.
class Responder {
public:
    bool start(const std::string& answer)
    {
        m_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in local { };
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof(local);
        if (m_fd < 0 || bind(m_fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) < 0
            || getsockname(m_fd, reinterpret_cast<sockaddr*>(&local), &length) < 0)
            return false;
        port = ntohs(local.sin_port);
        m_thread = std::thread([this, answer] {
            char buffer[512];
            while (!m_stop) {
                pollfd waiting { m_fd, POLLIN, 0 };
                if (poll(&waiting, 1, 20) <= 0)
                    continue;
                sockaddr_in from { };
                socklen_t fromLength = sizeof(from);
                ssize_t got = recvfrom(m_fd, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&from), &fromLength);
                if (got <= 0)
                    continue;
                {
                    std::lock_guard<std::mutex> hold(lock);
                    probes.push_back(std::string(buffer, static_cast<size_t>(got)));
                }
                for (int i = 0; i < 2; ++i)
                    sendto(m_fd, answer.data(), answer.size(), 0, reinterpret_cast<sockaddr*>(&from), fromLength);
            }
        });
        return true;
    }

    ~Responder()
    {
        m_stop = true;
        if (m_thread.joinable())
            m_thread.join();
        if (m_fd >= 0)
            close(m_fd);
    }

    uint16_t port { 0 };
    std::mutex lock;
    std::vector<std::string> probes;

private:
    int m_fd { -1 };
    std::atomic<bool> m_stop { false };
    std::thread m_thread;
};

// The system's sockets and clock, sending to 127.0.0.1 in place of the broadcast addresses.
class LoopbackPlatform final : public Platform {
public:
    Network network() override { return { true, 0x7f000001, 0xff000000 }; }
    std::unique_ptr<Socket> socket() override { return m_system->socket(); }
    uint64_t nowMs() override { return m_system->nowMs(); }
    std::vector<uint32_t> destinations(const Network&) override { return { 0x7f000001 }; }

private:
    std::unique_ptr<Platform> m_system { systemPlatform() };
};

static void loopback()
{
    std::string answer = "{\"Address\":\"http://127.0.0.1:8096\",\"Id\":\"loopback\",\"Name\":\"Loopback\",\"EndpointAddress\":null}";
    Responder responder;
    if (!check(responder.start(answer), "a responder on 127.0.0.1"))
        return;
    Service service({ responder.port }, { }, [] { return std::make_unique<LoopbackPlatform>(); });
    std::vector<std::string> lines;
    std::mutex linesLock;
    service.setLog([&](const std::string& line) {
        std::lock_guard<std::mutex> hold(linesLock);
        lines.push_back(line);
    });
    auto request = jellyfin(1000, 300);
    request.port = responder.port;
    auto started = std::chrono::steady_clock::now();
    check(service.start(request) == Refusal::None, "loopback: the service starts");
    auto events = drain(service, 3000);
    auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    bool answered = events.size() == 2 && events[0].type == Event::Type::Answer;
    check(answered, "loopback: one answer through real sockets, the doubles deduplicated", std::to_string(events.size()) + " events");
    if (answered) {
        check(events[0].address == "127.0.0.1" && events[0].port == responder.port && events[0].data == answer,
            "loopback: the responder's address, port and answer", events[0].address + ":" + std::to_string(events[0].port));
        check(events[0].elapsedMs < 500, "loopback: the first answer comes right away", std::to_string(events[0].elapsedMs) + " ms");
        check(events[1].type == Event::Type::Done && events[1].answers == 1, "loopback: done with one answer");
    }
    check(took >= 900 && took < 2000, "loopback: the run lasts its timeout", std::to_string(took) + " ms");
    std::lock_guard<std::mutex> holdProbes(responder.lock);
    check(!responder.probes.empty() && responder.probes[0] == kProbe, "loopback: the responder got the probe as given",
        std::to_string(responder.probes.size()) + " probes");
    std::lock_guard<std::mutex> hold(linesLock);
    check(!lines.empty() && lines.back().find("socket closed") != std::string::npos, "loopback: the log says the socket closed",
        lines.empty() ? "" : lines.back());
}

int main()
{
    fakeRuns();
    jsonChecks();
    serviceChecks();
    budgetChecks();
    loopback();
    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
