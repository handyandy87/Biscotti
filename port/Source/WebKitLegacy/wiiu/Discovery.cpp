/*
 * Discovery's run loop, its answer checks and the system's sockets. Nothing here includes WebKit,
 * so the Mac tests and discoverytest build it on its own.
 */

#include "Discovery.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <climits>
#include <chrono>
#include <cstring>
#include <netinet/in.h>
#include <poll.h>
#include <set>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

#ifdef __WIIU__
#include <coreinit/thread.h>
#include <malloc.h>
#include <nn/ac/ac_c.h>
#include <nn/ac/ac_cpp.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#include <pthread.h>
#endif

namespace Biscotti {
namespace Discovery {

// How long a receive waits at most, so a stop is noticed this soon.
static constexpr unsigned kStopCheckMs = 50;
// A run's thread needs little: a set of answers, a receive buffer on the heap and the log lines.
static constexpr size_t kStackSize = 64 * 1024;

const char* refusalName(Refusal refusal)
{
    switch (refusal) {
    case Refusal::None:
        return "none";
    case Refusal::Protocol:
        return "protocol";
    case Refusal::Port:
        return "port";
    case Refusal::Probe:
        return "probe";
    case Refusal::Starts:
        return "starts";
    case Refusal::Thread:
        return "thread";
    }
    return "none";
}

const char* errorName(Error error)
{
    switch (error) {
    case Error::Network:
        return "network";
    case Error::Socket:
        return "socket";
    case Error::Timeout:
        return "timeout";
    }
    return "timeout";
}

std::string formatAddress(uint32_t address)
{
    return std::to_string(address >> 24) + "." + std::to_string((address >> 16) & 0xff) + "." + std::to_string((address >> 8) & 0xff)
        + "." + std::to_string(address & 0xff);
}

std::vector<uint32_t> Platform::destinations(const Network& network)
{
    std::vector<uint32_t> addresses { 0xffffffff };
    if (network.address && network.netmask && network.netmask != 0xffffffff) {
        uint32_t subnet = network.address | ~network.netmask;
        if (subnet != 0xffffffff)
            addresses.push_back(subnet);
    }
    return addresses;
}

// UTF-8 with no NUL and no overlong forms or surrogates.
bool isText(const std::string& bytes)
{
    size_t i = 0;
    while (i < bytes.size()) {
        auto c = static_cast<unsigned char>(bytes[i]);
        if (!c)
            return false;
        if (c < 0x80) {
            ++i;
            continue;
        }
        size_t length;
        uint32_t code;
        if ((c & 0xe0) == 0xc0) {
            length = 2;
            code = c & 0x1f;
        } else if ((c & 0xf0) == 0xe0) {
            length = 3;
            code = c & 0x0f;
        } else if ((c & 0xf8) == 0xf0) {
            length = 4;
            code = c & 0x07;
        } else
            return false;
        if (i + length > bytes.size())
            return false;
        for (size_t j = 1; j < length; ++j) {
            auto next = static_cast<unsigned char>(bytes[i + j]);
            if ((next & 0xc0) != 0x80)
                return false;
            code = (code << 6) | (next & 0x3f);
        }
        static constexpr uint32_t smallest[] = { 0, 0, 0x80, 0x800, 0x10000 };
        if (code < smallest[length] || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
            return false;
        i += length;
    }
    return true;
}

namespace {

// A JSON syntax check with no tree built, at most kMaxDepth objects and arrays deep so an answer
// can't run the stack out.
class JSONCheck {
public:
    explicit JSONCheck(const std::string& text)
        : m_text(text)
    {
    }

    bool valid()
    {
        space();
        if (!value(0))
            return false;
        space();
        return m_at == m_text.size();
    }

private:
    static constexpr unsigned kMaxDepth = 32;

    bool more() const { return m_at < m_text.size(); }
    char peek() const { return more() ? m_text[m_at] : '\0'; }

    void space()
    {
        while (more() && (peek() == ' ' || peek() == '\t' || peek() == '\n' || peek() == '\r'))
            ++m_at;
    }

    bool literal(const char* word)
    {
        size_t length = strlen(word);
        if (m_text.compare(m_at, length, word))
            return false;
        m_at += length;
        return true;
    }

    bool digits()
    {
        size_t start = m_at;
        while (more() && peek() >= '0' && peek() <= '9')
            ++m_at;
        return m_at > start;
    }

    bool number()
    {
        if (peek() == '-')
            ++m_at;
        if (peek() == '0')
            ++m_at;
        else if (!digits())
            return false;
        if (peek() == '.') {
            ++m_at;
            if (!digits())
                return false;
        }
        if (peek() == 'e' || peek() == 'E') {
            ++m_at;
            if (peek() == '+' || peek() == '-')
                ++m_at;
            if (!digits())
                return false;
        }
        return true;
    }

    bool string()
    {
        if (peek() != '"')
            return false;
        ++m_at;
        while (more()) {
            auto c = static_cast<unsigned char>(m_text[m_at++]);
            if (c == '"')
                return true;
            if (c < 0x20)
                return false;
            if (c != '\\')
                continue;
            if (!more())
                return false;
            char escape = m_text[m_at++];
            if (escape == 'u') {
                for (int i = 0; i < 4; ++i) {
                    if (!more() || !isxdigit(static_cast<unsigned char>(m_text[m_at++])))
                        return false;
                }
            } else if (!strchr("\"\\/bfnrt", escape))
                return false;
        }
        return false;
    }

    bool value(unsigned depth)
    {
        switch (peek()) {
        case '{':
            return depth < kMaxDepth && members(depth, '}', true);
        case '[':
            return depth < kMaxDepth && members(depth, ']', false);
        case '"':
            return string();
        case 't':
            return literal("true");
        case 'f':
            return literal("false");
        case 'n':
            return literal("null");
        default:
            return number();
        }
    }

    // An object's members or an array's items, from the opening bracket to close.
    bool members(unsigned depth, char close, bool named)
    {
        ++m_at;
        space();
        if (peek() == close) {
            ++m_at;
            return true;
        }
        while (true) {
            if (named) {
                if (!string())
                    return false;
                space();
                if (peek() != ':')
                    return false;
                ++m_at;
                space();
            }
            if (!value(depth + 1))
                return false;
            space();
            if (peek() == close) {
                ++m_at;
                return true;
            }
            if (peek() != ',')
                return false;
            ++m_at;
            space();
        }
    }

    const std::string& m_text;
    size_t m_at { 0 };
};

} // namespace

bool isJSON(const std::string& bytes)
{
    return JSONCheck(bytes).valid();
}

Request clamped(Request request, const Limits& limits)
{
    request.timeoutMs = std::clamp(request.timeoutMs, limits.minTimeoutMs, limits.maxTimeoutMs);
    if (request.intervalMs)
        request.intervalMs = std::clamp(request.intervalMs, limits.minIntervalMs, request.timeoutMs);
    return request;
}

void run(const Request& request, const Limits& limits, Platform& platform, const std::atomic<bool>& stop,
    const std::function<void(Event&&)>& post, const std::function<void(const std::string&)>& log)
{
    auto say = [&](const std::string& line) {
        if (log)
            log(line);
    };
    auto fail = [&](Error error, unsigned elapsed, unsigned dropped) {
        say(std::string("error ") + errorName(error) + " after " + std::to_string(elapsed) + " ms");
        Event event;
        event.type = Event::Type::Error;
        event.error = error;
        event.elapsedMs = elapsed;
        event.dropped = dropped;
        post(std::move(event));
    };

    uint64_t start = platform.nowMs();
    auto network = platform.network();
    if (!network.up) {
        fail(Error::Network, 0, 0);
        return;
    }
    auto socket = platform.socket();
    if (!socket || !socket->open()) {
        fail(Error::Socket, 0, 0);
        return;
    }
    auto destinations = platform.destinations(network);
    std::string to;
    for (auto address : destinations)
        to += " " + formatAddress(address);
    say("probe of " + std::to_string(request.probe.size()) + " bytes to port " + std::to_string(request.port) + " at" + to + ", "
        + std::to_string(request.timeoutMs) + " ms, every " + std::to_string(request.intervalMs) + " ms");

    bool json = request.protocol == "udp-json";
    uint64_t deadline = start + request.timeoutMs;
    uint64_t nextSend = start;
    std::set<std::pair<std::string, std::string>> seen;
    unsigned answers = 0;
    unsigned dropped = 0;
    std::string data;
    bool sentOnce = false;

    while (!stop) {
        uint64_t now = platform.nowMs();
        auto elapsed = static_cast<unsigned>(now - start);
        if (now >= deadline || answers >= limits.maxAnswers)
            break;
        if (now >= nextSend) {
            bool sent = false;
            if (platform.network().up) {
                for (auto address : destinations)
                    sent = socket->send(address, request.port, request.probe) || sent;
            }
            if (!sent) {
                socket->close();
                fail(Error::Network, elapsed, dropped);
                return;
            }
            sentOnce = true;
            nextSend = request.intervalMs ? now + request.intervalMs : deadline;
        }
        uint64_t until = std::min(nextSend, deadline);
        auto wait = static_cast<unsigned>(std::min<uint64_t>(until > now ? until - now : 0, kStopCheckMs));
        uint32_t from = 0;
        uint16_t fromPort = 0;
        auto result = socket->receive(wait, limits.maxAnswer + 1, data, from, fromPort);
        if (result == Socket::Receive::Failed) {
            socket->close();
            fail(Error::Network, static_cast<unsigned>(platform.nowMs() - start), dropped);
            return;
        }
        if (result == Socket::Receive::Nothing)
            continue;

        elapsed = static_cast<unsigned>(platform.nowMs() - start);
        auto address = formatAddress(from);
        const char* reason = nullptr;
        if (data.size() > limits.maxAnswer)
            reason = "too big";
        else if (!isText(data))
            reason = "not text";
        else if (json && !isJSON(data))
            reason = "not JSON";
        if (reason) {
            ++dropped;
            say("dropped " + std::to_string(data.size()) + " bytes from " + address + ": " + reason);
            continue;
        }
        if (!seen.emplace(address, data).second)
            continue;
        ++answers;
        say("answer " + std::to_string(answers) + " from " + address + ":" + std::to_string(fromPort) + ", " + std::to_string(data.size())
            + " bytes, " + std::to_string(elapsed) + " ms");
        Event event;
        event.type = Event::Type::Answer;
        event.address = address;
        event.port = fromPort;
        event.data = data;
        event.elapsedMs = elapsed;
        post(std::move(event));
    }

    socket->close();
    auto elapsed = static_cast<unsigned>(platform.nowMs() - start);
    if (stop) {
        say("stopped after " + std::to_string(elapsed) + " ms, socket closed");
        return;
    }
    if (!answers) {
        fail(sentOnce ? Error::Timeout : Error::Network, elapsed, dropped);
        return;
    }
    say("done after " + std::to_string(elapsed) + " ms: " + std::to_string(answers) + " answers, " + std::to_string(dropped)
        + " dropped, socket closed");
    Event event;
    event.type = Event::Type::Done;
    event.answers = answers;
    event.dropped = dropped;
    event.elapsedMs = elapsed;
    post(std::move(event));
}

namespace {

class SystemSocket final : public Socket {
public:
    ~SystemSocket() override { close(); }

    bool open() override
    {
        m_fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (m_fd < 0)
            return false;
        int on = 1;
        sockaddr_in local { };
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_ANY);
        if (setsockopt(m_fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on)) < 0
            || bind(m_fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) < 0) {
            close();
            return false;
        }
        return true;
    }

    bool send(uint32_t address, uint16_t port, const std::string& bytes) override
    {
        sockaddr_in to { };
        to.sin_family = AF_INET;
        to.sin_port = htons(port);
        to.sin_addr.s_addr = htonl(address);
        return sendto(m_fd, bytes.data(), bytes.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof(to)) == static_cast<ssize_t>(bytes.size());
    }

    Receive receive(unsigned timeoutMs, size_t capacity, std::string& data, uint32_t& address, uint16_t& port) override
    {
        pollfd waiting { m_fd, POLLIN, 0 };
        int ready = poll(&waiting, 1, static_cast<int>(timeoutMs));
        if (ready < 0)
            return errno == EINTR ? Receive::Nothing : Receive::Failed;
        if (!ready)
            return Receive::Nothing;
        if (waiting.revents & (POLLERR | POLLNVAL))
            return Receive::Failed;
        data.resize(capacity);
        sockaddr_in from { };
        socklen_t fromLength = sizeof(from);
        ssize_t got = recvfrom(m_fd, data.data(), capacity, 0, reinterpret_cast<sockaddr*>(&from), &fromLength);
        if (got < 0) {
            data.clear();
            // A broadcast that comes back as a refusal from some host shows up as ECONNREFUSED on
            // some systems; that one isn't the network going away.
            return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ECONNREFUSED ? Receive::Nothing : Receive::Failed;
        }
        data.resize(static_cast<size_t>(got));
        address = ntohl(from.sin_addr.s_addr);
        port = ntohs(from.sin_port);
        return Receive::Datagram;
    }

    void close() override
    {
        if (m_fd >= 0)
            ::close(m_fd);
        m_fd = -1;
    }

private:
    int m_fd { -1 };
};

class SystemPlatform final : public Platform {
public:
    Network network() override
    {
        Network network;
#ifdef __WIIU__
        BOOL connected = FALSE;
        if (NNResult_IsFailure(ACIsApplicationConnected(&connected)) || !connected)
            return network;
        ACGetAssignedAddress(&network.address);
        nn::ac::GetAssignedSubnet(&network.netmask);
        network.up = network.address != 0;
#else
        // The first interface that's up, not loopback and has a broadcast address.
        ifaddrs* interfaces = nullptr;
        if (getifaddrs(&interfaces))
            return network;
        for (auto* entry = interfaces; entry; entry = entry->ifa_next) {
            if (!entry->ifa_addr || entry->ifa_addr->sa_family != AF_INET || !entry->ifa_netmask)
                continue;
            if (!(entry->ifa_flags & IFF_UP) || (entry->ifa_flags & IFF_LOOPBACK) || !(entry->ifa_flags & IFF_BROADCAST))
                continue;
            network.address = ntohl(reinterpret_cast<sockaddr_in*>(entry->ifa_addr)->sin_addr.s_addr);
            network.netmask = ntohl(reinterpret_cast<sockaddr_in*>(entry->ifa_netmask)->sin_addr.s_addr);
            network.up = true;
            break;
        }
        freeifaddrs(interfaces);
#endif
        return network;
    }

    std::unique_ptr<Socket> socket() override { return std::make_unique<SystemSocket>(); }

    uint64_t nowMs() override
    {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }
};

} // namespace

std::unique_ptr<Platform> systemPlatform()
{
    return std::make_unique<SystemPlatform>();
}

// The run's thread: a Cafe OS thread on the console, with a stack of its own and any core, and a
// pthread elsewhere. Not std::thread, since WebKit builds without exceptions and a thread that
// won't start has to come back as false.
struct Worker {
    std::function<void()> body;
#ifdef __WIIU__
    OSThread thread { };
    uint8_t* stack { nullptr };

    static int entry(int, const char** self)
    {
        static_cast<Worker*>(static_cast<void*>(const_cast<char**>(self)))->body();
        return 0;
    }

    bool start()
    {
        stack = static_cast<uint8_t*>(memalign(16, kStackSize));
        if (!stack)
            return false;
        if (!OSCreateThread(&thread, entry, 1, reinterpret_cast<char*>(this), stack + kStackSize, kStackSize, 16, OS_THREAD_ATTRIB_AFFINITY_ANY)) {
            free(stack);
            stack = nullptr;
            return false;
        }
        OSSetThreadName(&thread, "Discovery");
        OSResumeThread(&thread);
        return true;
    }

    void join()
    {
        OSJoinThread(&thread, nullptr);
        free(stack);
        stack = nullptr;
    }
#else
    pthread_t thread { };

    static void* entry(void* self)
    {
        static_cast<Worker*>(self)->body();
        return nullptr;
    }

    bool start()
    {
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, kStackSize);
        bool started = !pthread_create(&thread, &attributes, entry, this);
        pthread_attr_destroy(&attributes);
        return started;
    }

    void join() { pthread_join(thread, nullptr); }
#endif
};

Service::Service(std::vector<uint16_t> ports, Limits limits, PlatformFactory platform)
    : m_ports(std::move(ports))
    , m_limits(limits)
    , m_platform(std::move(platform))
{
}

Service::~Service()
{
    stop();
    join();
}

uint64_t Service::clockMs()
{
    if (!m_clock)
        m_clock = m_platform();
    return m_clock ? m_clock->nowMs() : 0;
}

void Service::refill(uint64_t now)
{
    if (!m_tokensSet) {
        m_tokens = m_limits.maxStarts;
        m_refilledAt = now;
        m_tokensSet = true;
        return;
    }
    if (!m_limits.refillMs || m_tokens >= m_limits.maxStarts)
        return;
    uint64_t back = (now - m_refilledAt) / m_limits.refillMs;
    if (!back)
        return;
    m_tokens = static_cast<unsigned>(std::min<uint64_t>(m_limits.maxStarts, m_tokens + back));
    m_refilledAt = m_tokens >= m_limits.maxStarts ? now : m_refilledAt + back * m_limits.refillMs;
}

void Service::resetStarts()
{
    if (!m_limits.refillMs)
        m_tokens = m_limits.maxStarts;
}

unsigned Service::nextStartMs()
{
    auto now = clockMs();
    refill(now);
    if (m_tokens)
        return 0;
    if (!m_limits.refillMs)
        return UINT_MAX;
    return static_cast<unsigned>(m_limits.refillMs - (now - m_refilledAt));
}

Refusal Service::start(const Request& asked)
{
    stop();
    if (asked.protocol != "udp" && asked.protocol != "udp-json")
        return Refusal::Protocol;
    if (!asked.port || std::find(m_ports.begin(), m_ports.end(), asked.port) == m_ports.end())
        return Refusal::Port;
    if (asked.probe.empty() || asked.probe.size() > m_limits.maxProbe)
        return Refusal::Probe;
    auto now = clockMs();
    refill(now);
    if (!m_tokens)
        return Refusal::Starts;
    if (m_tokens == m_limits.maxStarts)
        m_refilledAt = now;
    --m_tokens;
    // The last run's thread had stop set above and sees it within kStopCheckMs.
    join();

    auto request = clamped(asked, m_limits);
    auto stopFlag = std::make_shared<std::atomic<bool>>(false);
    auto queue = std::make_shared<Queue>();
    auto platform = m_platform();
    if (!platform)
        return Refusal::Thread;
    auto limits = m_limits;
    auto log = m_log;
    auto worker = std::make_unique<Worker>();
    worker->body = [request, limits, stopFlag, queue, log, platform = std::shared_ptr<Platform>(std::move(platform))] {
        run(request, limits, *platform, *stopFlag, [&](Event&& event) {
            std::lock_guard<std::mutex> hold(queue->lock);
            queue->events.push_back(std::move(event));
        }, log);
    };
    if (!worker->start())
        return Refusal::Thread;
    m_worker = std::move(worker);
    m_stop = std::move(stopFlag);
    m_queue = std::move(queue);
    m_running = true;
    return Refusal::None;
}

void Service::stop()
{
    if (m_stop)
        *m_stop = true;
    m_stop = nullptr;
    m_queue = nullptr;
    m_running = false;
}

void Service::join()
{
    if (m_worker)
        m_worker->join();
    m_worker = nullptr;
}

std::vector<Event> Service::takeEvents()
{
    std::vector<Event> events;
    if (!m_queue)
        return events;
    {
        std::lock_guard<std::mutex> hold(m_queue->lock);
        events.swap(m_queue->events);
    }
    for (auto& event : events) {
        if (event.type != Event::Type::Answer) {
            // The run is over: its thread exits right after this event.
            m_running = false;
            m_stop = nullptr;
            m_queue = nullptr;
            break;
        }
    }
    return events;
}

} // namespace Discovery
} // namespace Biscotti
