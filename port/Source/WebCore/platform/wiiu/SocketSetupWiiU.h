// Receive buffers for the app's TCP sockets. On the console a socket gets 8 KB to receive into
// unless it asks for more, and TCP brings in no more than that a round trip. Each new socket gets
// set up before it connects, since the window scale option only goes out on the SYN: SO_WINSCALE,
// SO_TCPSACK, then SO_RCVBUF, read back after. The socket library's own buffers take up to 128 KB
// that way. Pages' sockets ask for 64 KB, WEBKIT_RECEIVE_BUFFER=<bytes> changes that, and the
// player's ask for 128 KB.
//
// A size the library refuses gets stepped down once, and the size that took then caps every
// later socket, so only the first refusal costs extra calls. Every refusal logs errno and the
// library's own code, since wut turns several of its codes into errno 22.
//
// The player can also hand the library memory of its own with somemopt, with
// PLAYER_SOCKET_MEMORY=<bytes>, 128 KB to 3 MB, and none when it's 0 or unset.
// PLAYER_SOCKET_POOL_FLAGS=big splits it half big buffers, half small, rather than 20 to 80. It
// goes over once, from a thread that waits inside somemopt until the library shuts down, and the
// player's sockets then set SO_RUSRBUF before SO_RCVBUF and ask for 256 KB. Pages never use it,
// since idle sockets would hold the memory the player needs.
//
// A process gets about 32 sockets, and wut's poll and select refuse any past the 32nd, so the
// log gets a line each time more are open at once than ever before. That count only covers
// sockets set up here that go back through close().
//
// Header only, so WebCore's curl and the player share one copy of the state. On the Mac only
// SO_RCVBUF gets set, with no stepping down.
//
// Internal.

#pragma once

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

#ifdef __WIIU__
#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <malloc.h>
#include <nn/nets2/somemopt.h>
#include <nsysnet/_socket.h>
#include <wiiucompat.h>
#endif

namespace SocketSetup {

constexpr int kPageReceiveBuffer = 64 * 1024;
constexpr int kPlayerReceiveBuffer = 128 * 1024;
constexpr int kPlayerPoolReceiveBuffer = 256 * 1024;

// A counter every core touches, on 64 bytes of its own so no other store lands in its reservation
// granule.
struct alignas(64) SharedCount {
    std::atomic<int> value { 0 };
};

// Sockets set up here and not closed yet.
inline std::atomic<int>& openCount()
{
    static SharedCount count;
    return count.value;
}

// The most open at once since the last takePeakOpen().
inline std::atomic<int>& peakOpen()
{
    static SharedCount peak;
    return peak.value;
}

inline int takePeakOpen()
{
    return peakOpen().exchange(openCount().load());
}

namespace Detail {

// Tried in turn, below a size the library refused, until one takes.
constexpr int kSmallerBuffers[] = { 192 * 1024, 128 * 1024, 96 * 1024, 64 * 1024, 48 * 1024, 32 * 1024, 16 * 1024 };

// The most a socket gets after a refusal, with and without SO_RUSRBUF: 0 until one is refused,
// -1 when nothing took.
inline std::atomic<int>& ceiling(bool pool)
{
    static std::atomic<int> withPool { 0 };
    static std::atomic<int> withoutPool { 0 };
    return pool ? withPool : withoutPool;
}

inline void add(std::string* said, const char* text)
{
    if (!said)
        return;
    if (!said->empty())
        *said += ", ";
    *said += text;
}

// The library's own code for the last call that failed on this thread.
inline int lastCode()
{
#ifdef __WIIU__
    return RPLWRAP(socketlasterr)();
#else
    return errno;
#endif
}

inline bool setOption(int socket, const char* name, int option, int value, std::string* said)
{
    char text[64];
    bool took = !setsockopt(socket, SOL_SOCKET, option, &value, sizeof(value));
    if (took)
        snprintf(text, sizeof(text), "%s took", name);
    else {
        int error = errno;
        snprintf(text, sizeof(text), "%s refused, errno %d, code %d", name, error, lastCode());
    }
    add(said, text);
    return took;
}

inline bool setReceiveBuffer(int socket, int size, std::string* said)
{
    char name[32];
    snprintf(name, sizeof(name), "SO_RCVBUF %d", size);
    return setOption(socket, name, SO_RCVBUF, size, said);
}

#ifdef __WIIU__
constexpr uint32_t kMostMemory = 0x300000;
constexpr uint32_t kLeastMemory = 0x20000;
constexpr uint32_t kStack = 16 * 1024;

struct Pool {
    uint32_t size { 0 };
    SOMemOptFlags flags { SOMEMOPT_FLAGS_NONE };
    void* memory { nullptr };
    OSThread thread;
    // Set once somemopt's init comes back. An init the library took only comes back at shutdown.
    std::atomic<bool> ended { false };
    // Set while a thread is inside the wait or about to go in. The init thread cancels the wait
    // until it's clear, so a refused init can't leave a wait with nothing to end it.
    std::atomic<bool> waiting { false };
    std::atomic<bool> took { false };
};

inline Pool& pool()
{
    static Pool pool;
    return pool;
}

inline int bytesUsed()
{
    return somemopt(SOMEMOPT_REQUEST_GET_BYTES_USED, nullptr, 0, SOMEMOPT_FLAGS_NONE);
}

inline int runPool(int, const char**)
{
    auto& state = pool();
    int result = somemopt(SOMEMOPT_REQUEST_INIT, state.memory, state.size, state.flags);
    int error = errno;
    int code = lastCode();
    state.ended = true;
    // Code 50 is the library shutting down, which ends an init it took.
    OSReport("sockets: somemopt init came back %d, errno %d, code %d, %d bytes in use\n", result, error, code,
        bytesUsed());
    while (state.waiting) {
        somemopt(SOMEMOPT_REQUEST_CANCEL_WAIT, nullptr, 0, SOMEMOPT_FLAGS_NONE);
        OSSleepTicks(OSMillisecondsToTicks(5));
    }
    // The library only lets go of memory it never took, or at shutdown.
    if (!state.took)
        free(state.memory);
    return 0;
}

inline bool handOverPool()
{
    const char* value = getenv("PLAYER_SOCKET_MEMORY");
    uint32_t size = value ? static_cast<uint32_t>(strtoul(value, nullptr, 10)) : 0;
    if (!size)
        return false;
    auto& state = pool();
    const char* flags = getenv("PLAYER_SOCKET_POOL_FLAGS");
    bool big = flags && !strcmp(flags, "big");
    state.flags = big ? SOMEMOPT_FLAGS_BIG_BUFFERS : SOMEMOPT_FLAGS_NONE;
    state.size = std::clamp(size, kLeastMemory, kMostMemory) & ~0x3fu;
    OSReport("sockets: %d bytes in use before handing %u KB over, %s\n", bytesUsed(), state.size / 1024,
        big ? "big buffers" : "no flags");
    state.memory = memalign(0x40, state.size);
    auto* stack = static_cast<uint8_t*>(memalign(16, kStack));
    // The placement table's SOCKET_MEMORY row: core 2, since the thread waits in somemopt for as
    // long as the process has sockets.
    int core = 2, priority = 16;
    wiiu_thread_place("SOCKET_MEMORY", &core, &priority);
    if (!state.memory || !stack
        || !OSCreateThread(&state.thread, runPool, 0, nullptr, stack + kStack, kStack, priority,
            static_cast<OSThreadAttributes>(wiiu_thread_affinity(core) | OS_THREAD_ATTRIB_DETACHED))) {
        OSReport("sockets: no thread to hand %u KB over from\n", state.size / 1024);
        free(state.memory);
        free(stack);
        return false;
    }
    OSSetThreadName(&state.thread, "Socket memory");
    OSResumeThread(&state.thread);

    state.waiting = true;
    int waited = -1;
    int error = 0;
    int code = 0;
    if (!state.ended) {
        waited = somemopt(SOMEMOPT_REQUEST_WAIT_FOR_INIT, nullptr, 0, SOMEMOPT_FLAGS_NONE);
        error = errno;
        code = lastCode();
    }
    bool took = waited >= 0 && !state.ended;
    state.took = took;
    state.waiting = false;
    OSReport("sockets: after the wait, %s, came back %d, errno %d, code %d, %d bytes in use\n",
        took ? "the library took the memory" : "no memory handed over", waited, error, code, bytesUsed());
    return took;
}
#endif

// A socket the setup counted. Logs each time more are open at once than ever before.
inline void opened()
{
#ifdef __WIIU__
    static std::atomic<int> most { 0 };
    int now = ++openCount();
    int peak = peakOpen().load();
    while (now > peak && !peakOpen().compare_exchange_weak(peak, now)) { }
    int before = most.load();
    while (now > before) {
        if (most.compare_exchange_weak(before, now)) {
            OSReport("sockets: %d open, the most so far\n", now);
            break;
        }
    }
#endif
}

} // namespace Detail

// Closes a socket set up here, for curl's CURLOPT_CLOSESOCKETFUNCTION.
inline int close(int socket)
{
    --openCount();
    return ::close(socket);
}

// Sets a new socket up before it connects, and gives back its receive buffer as the socket
// reports it, or -1. receiveBuffer 0 leaves the system's. pool sets SO_RUSRBUF first and caps
// the size apart from sockets without it. said, when there's one, gets what each option did.
inline int apply(int socket, int receiveBuffer, bool pool, std::string* said)
{
#ifdef __WIIU__
    Detail::setOption(socket, "SO_WINSCALE", SO_WINSCALE, 1, said);
    Detail::setOption(socket, "SO_TCPSACK", SO_TCPSACK, 1, said);
    if (pool)
        Detail::setOption(socket, "SO_RUSRBUF", SO_RUSRBUF, 1, said);
    auto& ceiling = Detail::ceiling(pool);
    int most = ceiling.load();
    if (receiveBuffer > 0 && most >= 0) {
        int size = most ? std::min(receiveBuffer, most) : receiveBuffer;
        if (!Detail::setReceiveBuffer(socket, size, said)) {
            int took = -1;
            for (int smaller : Detail::kSmallerBuffers) {
                if (smaller < size && Detail::setReceiveBuffer(socket, smaller, said)) {
                    took = smaller;
                    break;
                }
            }
            ceiling = took;
            const char* which = pool ? "with SO_RUSRBUF" : "without SO_RUSRBUF";
            if (took > 0)
                OSReport("sockets: SO_RCVBUF %d refused and %d took, so sockets %s ask for %d at most\n", size,
                    took, which, took);
            else
                OSReport("sockets: SO_RCVBUF %d and every size below it refused, so sockets %s keep the system's\n",
                    size, which);
        }
    } else if (receiveBuffer > 0)
        Detail::add(said, "SO_RCVBUF left alone, since no size took before");
#else
    (void)pool;
    if (receiveBuffer > 0)
        Detail::setReceiveBuffer(socket, receiveBuffer, said);
#endif
    int value = 0;
    socklen_t length = sizeof(value);
    return getsockopt(socket, SOL_SOCKET, SO_RCVBUF, &value, &length) ? -1 : value;
}

// Whether the player's sockets use memory handed to the library. The first call hands it over
// and waits for the library to take it.
inline bool playerPool()
{
#ifdef __WIIU__
    static const bool took = Detail::handOverPool();
    return took;
#else
    return false;
#endif
}

// A player's socket. receiveBuffer below 0 asks for 128 KB, or 256 KB with the pool, and 0 leaves
// the system's.
inline int setUpPlayerSocket(int socket, int receiveBuffer, std::string* said)
{
    Detail::opened();
    if (!receiveBuffer)
        return apply(socket, 0, false, said);
    bool pool = playerPool();
    if (receiveBuffer < 0)
        receiveBuffer = pool ? kPlayerPoolReceiveBuffer : kPlayerReceiveBuffer;
    return apply(socket, receiveBuffer, pool, said);
}

#ifdef __WIIU__
// A page's socket, from WebCore's curl. Each different way the setup goes shows up once in the
// system log.
inline void setUpPageSocket(int socket)
{
    Detail::opened();
    static const int receiveBuffer = [] {
        const char* value = getenv("WEBKIT_RECEIVE_BUFFER");
        return value ? atoi(value) : kPageReceiveBuffer;
    }();
    std::string said;
    int got = apply(socket, receiveBuffer, false, &said);
    said += ", receive buffer " + std::to_string(got);
    static std::mutex lock;
    static std::vector<std::string> seen;
    std::lock_guard<std::mutex> locker(lock);
    if (seen.size() >= 8 || std::find(seen.begin(), seen.end(), said) != seen.end())
        return;
    seen.push_back(said);
    OSReport("sockets: a page's socket: %s\n", said.c_str());
}
#endif

} // namespace SocketSetup
