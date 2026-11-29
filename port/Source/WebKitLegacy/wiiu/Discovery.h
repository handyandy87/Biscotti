/*
 * Discovery: finds servers on the local network by UDP broadcast. A run sends a probe to the
 * broadcast addresses from one socket on a thread of its own, every intervalMs until timeoutMs, and
 * reports each answer once. The socket is closed when the run ends. Plain C++ over BSD sockets, so
 * the Mac and CI run it too. window.wiiu.discovery is the page's side of it, and a native app can
 * use Service as it is.
 *
 * What it doesn't do: no mDNS, no listening port, no sending anywhere but 255.255.255.255 and the
 * console's own subnet broadcast address, and only to ports the app allows, none by default. The
 * probe is the caller's, capped at Limits::maxProbe, so a page can ask the LAN who's there and
 * nothing more.
 *
 * Provisional.
 */

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace Biscotti {
namespace Discovery {

// window.wiiu.discovery.version and capabilities.discovery.version. Goes up when what start() takes
// or what the events carry changes.
constexpr int kVersion = 1;

struct Limits {
    size_t maxProbe { 256 };
    // An answer bigger than this is dropped, not cut.
    size_t maxAnswer { 1024 };
    // A run ends with done once it has reported this many.
    unsigned maxAnswers { 32 };
    // Starts a Service takes in a row. They come back one per refillMs, so a page that looks again a
    // while later can, and one that loops on start() is held to the refill rate.
    unsigned maxStarts { 6 };
    unsigned refillMs { 20000 };
    unsigned minTimeoutMs { 500 };
    unsigned maxTimeoutMs { 15000 };
    unsigned minIntervalMs { 250 };
};

struct Request {
    // "udp" reports any text answer, "udp-json" only answers that are one JSON value.
    std::string protocol { "udp" };
    uint16_t port { 0 };
    std::string probe;
    unsigned timeoutMs { 3000 };
    // 0 sends the probe once.
    unsigned intervalMs { 1000 };
};

enum class Refusal {
    None,
    Protocol,
    // The app doesn't allow the port.
    Port,
    // Empty or longer than maxProbe.
    Probe,
    // No start left in the budget.
    Starts,
    // The thread wouldn't start.
    Thread,
};
const char* refusalName(Refusal);

enum class Error {
    // Not connected, or the network went away during the run.
    Network,
    // No socket to be had, or it wouldn't take SO_BROADCAST or bind.
    Socket,
    // Time ran out with no answer.
    Timeout,
};
const char* errorName(Error);

// One answer, then done or error once at the end of a run. stop() ends a run with neither.
struct Event {
    enum class Type { Answer, Done, Error };
    Type type { Type::Answer };
    // Answer: who sent it, as dotted quad and port, and what it said.
    std::string address;
    uint16_t port { 0 };
    std::string data;
    // Milliseconds since the run started.
    unsigned elapsedMs { 0 };
    // Done: answers reported. Done and Error: answers dropped as too big, not text, not JSON when
    // the protocol wants it, or past maxAnswers.
    unsigned answers { 0 };
    unsigned dropped { 0 };
    Error error { Error::Timeout };
};

// What the console's network looks like. Addresses are in host byte order.
struct Network {
    bool up { false };
    uint32_t address { 0 };
    uint32_t netmask { 0 };
};

// One UDP socket.
class Socket {
public:
    virtual ~Socket() = default;
    // With SO_BROADCAST on and bound to any port. False when there's no socket to be had.
    virtual bool open() = 0;
    virtual bool send(uint32_t address, uint16_t port, const std::string& bytes) = 0;
    enum class Receive { Datagram, Nothing, Failed };
    // Waits up to timeoutMs for one datagram of at most capacity bytes. A bigger one comes back cut
    // to capacity.
    virtual Receive receive(unsigned timeoutMs, size_t capacity, std::string& data, uint32_t& address, uint16_t& port) = 0;
    virtual void close() = 0;
};

// What a run reaches the system through. Tests give it fakes.
class Platform {
public:
    virtual ~Platform() = default;
    virtual Network network() = 0;
    virtual std::unique_ptr<Socket> socket() = 0;
    virtual uint64_t nowMs() = 0;
    // Where the probe goes: 255.255.255.255, and the subnet's broadcast address when it differs.
    virtual std::vector<uint32_t> destinations(const Network&);
};

// The console's network and sockets, or the Mac's.
std::unique_ptr<Platform> systemPlatform();

std::string formatAddress(uint32_t);
bool isText(const std::string&);
// Whether bytes is one JSON value with nothing but whitespace around it.
bool isJSON(const std::string&);
// timeoutMs and intervalMs brought into limits.
Request clamped(Request, const Limits&);

// One run on the calling thread, to its end or until stop is set. post gets each event as it
// happens and log a line for each step.
void run(const Request&, const Limits&, Platform&, const std::atomic<bool>& stop, const std::function<void(Event&&)>& post,
    const std::function<void(const std::string&)>& log = { });

struct Worker;

// Runs on a thread of its own, one at a time. Calls come from one thread, the one that takes the
// events.
class Service {
public:
    using PlatformFactory = std::function<std::unique_ptr<Platform>()>;
    explicit Service(std::vector<uint16_t> ports, Limits = { }, PlatformFactory = systemPlatform);
    ~Service();

    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;

    // Stops a run that's going and starts this one. A refused start leaves no run going.
    Refusal start(const Request&);
    // Ends the run with no event. The thread notices within 50 ms and closes its socket.
    void stop();
    // From start() until takeEvents() hands out its done or error, or stop().
    bool running() const { return m_running; }
    // The run's events since the last call, in order.
    std::vector<Event> takeEvents();
    // With refillMs set the budget is a bucket on the clock and this does nothing. With refillMs 0 it
    // is a plain count that this fills again.
    void resetStarts();
    // Ms until a start is allowed: 0 when one is, UINT_MAX when none will come back.
    unsigned nextStartMs();

    const std::vector<uint16_t>& ports() const { return m_ports; }
    const Limits& limits() const { return m_limits; }
    void setLog(std::function<void(const std::string&)> log) { m_log = std::move(log); }

private:
    void join();

    std::vector<uint16_t> m_ports;
    Limits m_limits;
    PlatformFactory m_platform;
    std::function<void(const std::string&)> m_log;
    uint64_t clockMs();
    void refill(uint64_t now);

    std::shared_ptr<Platform> m_clock;
    unsigned m_tokens { 0 };
    bool m_tokensSet { false };
    // When the last token came back, or the bucket last became full.
    uint64_t m_refilledAt { 0 };
    bool m_running { false };
    std::unique_ptr<Worker> m_worker;
    std::shared_ptr<std::atomic<bool>> m_stop;

    struct Queue {
        std::mutex lock;
        std::vector<Event> events;
    };
    std::shared_ptr<Queue> m_queue;
};

} // namespace Discovery
} // namespace Biscotti
