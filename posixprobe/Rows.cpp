// One check per row of the POSIX status page. Plain POSIX and nothing from wut, so the Mac builds it
// as is. Every wait has a deadline, since a hung row on the console costs a reboot.

#include "Probe.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <string>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>
#include <vector>
#ifdef __APPLE__
#include <sys/random.h>
#endif

extern "C" {
struct LinkEntry {
    const char* name;
    // Not null when the link has the call.
    const void* present;
};
// Made at build time from calls.txt: CMake links one reference to each name on the console, and the
// Mac build takes a weak reference.
extern const LinkEntry posixprobeLinkTable[];
}

namespace posixprobe {

namespace {

Emit gEmit;
std::string gSkipList;

bool wanted(const char* name)
{
    std::string padded = " " + gSkipList + " ";
    if (padded.find(std::string(" ") + name + " ") == std::string::npos)
        return true;
    gEmit(name, "skip", "on the skip list");
    return false;
}

void row(const char* name, bool pass, const char* format, ...) __attribute__((format(printf, 3, 4)));
void row(const char* name, bool pass, const char* format, ...)
{
    char detail[200];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(detail, sizeof(detail), format, arguments);
    va_end(arguments);
    gEmit(name, pass ? "pass" : "fail", detail);
}

void skip(const char* name, const char* reason)
{
    gEmit(name, "skip", reason);
}

double nowMs()
{
    timespec ts {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

std::string join(const char* dir, const char* name)
{
    return std::string(dir) + "/" + name;
}

bool writeAll(int fd, const void* data, size_t length)
{
    return write(fd, data, length) == static_cast<ssize_t>(length);
}

bool slurp(const std::string& path, std::string& out)
{
    int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return false;
    char buffer[2048];
    ssize_t got;
    out.clear();
    while ((got = read(fd, buffer, sizeof(buffer))) > 0)
        out.append(buffer, got);
    close(fd);
    return got == 0;
}

}

void setSkipList(const char* names)
{
    gSkipList = names;
    for (char& c : gSkipList)
        if (c == '\n' || c == '\r' || c == '\t')
            c = ' ';
}

void runFileRows(const char* workDir, Emit emit)
{
    gEmit = emit;
    mkdir(workDir, 0777);
    std::string a = join(workDir, "a.bin"), b = join(workDir, "b.bin"), c = join(workDir, "sub");
    unlink(a.c_str());
    unlink(b.c_str());
    rmdir(c.c_str());

    int fd = open(a.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0666);
    std::string back;
    bool ok = fd >= 0 && writeAll(fd, "hello", 5);
    int err = errno;
    if (fd >= 0)
        close(fd);
    ok = ok && slurp(a, back) && back == "hello";
    row("files.open_write_read", ok, "errno=%d size=%zu", ok ? 0 : err, back.size());

    struct stat st {};
    ok = stat(a.c_str(), &st) == 0 && st.st_size == 5 && S_ISREG(st.st_mode);
    row("files.stat", ok, "size=%lld regular=%d", static_cast<long long>(st.st_size), S_ISREG(st.st_mode) ? 1 : 0);

    bool made = mkdir(c.c_str(), 0777) == 0;
    int made_errno = made ? 0 : errno;
    int count = 0;
    if (DIR* dir = opendir(workDir)) {
        while (dirent* entry = readdir(dir))
            if (!strcmp(entry->d_name, "sub") || !strcmp(entry->d_name, "a.bin"))
                ++count;
        closedir(dir);
    }
    bool removed = made && rmdir(c.c_str()) == 0;
    row("files.mkdir_readdir", made && count == 2 && removed, "mkdir=%d(errno %d) listed=%d rmdir=%d", made, made_errno, count, removed);

    // Truncating an existing file with no O_CREAT.
    fd = open(a.c_str(), O_TRUNC | O_RDWR);
    err = errno;
    row("files.open_trunc_rdwr", fd >= 0, "fd=%d errno=%d", fd, fd < 0 ? err : 0);
    if (fd >= 0)
        close(fd);

    // Seek past EOF: the file device refuses it, libwiiucompat fills the gap with zeros.
    fd = open(a.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0666);
    ok = false;
    char detail[100];
    snprintf(detail, sizeof(detail), "open failed errno=%d", errno);
    if (fd >= 0) {
        off_t at = lseek(fd, 1000, SEEK_SET);
        int seek_errno = errno;
        bool wrote = at == 1000 && writeAll(fd, "x", 1);
        close(fd);
        std::string data;
        bool read_back = wrote && slurp(a, data) && data.size() == 1001;
        bool zeros = read_back && data.find_first_not_of('\0') == 1000;
        ok = zeros;
        snprintf(detail, sizeof(detail), "lseek=%lld(errno %d) size=%zu zero_gap=%d", static_cast<long long>(at),
            at < 0 ? seek_errno : 0, data.size(), zeros);
    }
    row("files.seek_past_eof", ok, "%s", detail);

    fd = open(a.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0666);
    ok = fd >= 0 && ftruncate(fd, 4096) == 0 && fstat(fd, &st) == 0 && st.st_size == 4096;
    err = errno;
    if (fd >= 0)
        close(fd);
    row("files.ftruncate_grow", ok, "errno=%d size=%lld", ok ? 0 : err, static_cast<long long>(st.st_size));

    // Rename over an existing file: POSIX replaces it, the console's file device says EEXIST.
    fd = open(a.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0666);
    writeAll(fd, "new", 3);
    close(fd);
    fd = open(b.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0666);
    writeAll(fd, "old", 3);
    close(fd);
    int renamed = rename(a.c_str(), b.c_str());
    err = errno;
    std::string target;
    slurp(b, target);
    row("files.rename_over", renamed == 0 && target == "new", "rename=%d errno=%d target=%s", renamed, renamed ? err : 0, target.c_str());

    fd = open(b.c_str(), O_WRONLY | O_APPEND);
    ok = fd >= 0 && writeAll(fd, "!", 1) && fsync(fd) == 0;
    err = errno;
    if (fd >= 0)
        close(fd);
    row("files.fsync", ok, "errno=%d", ok ? 0 : err);

    // A buffer that isn't 32-bit aligned, the way a parser hands one over.
    char raw[64];
    char* odd = raw + 1;
    memset(odd, 'z', 16);
    fd = open(b.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0666);
    ok = fd >= 0 && writeAll(fd, odd, 16) && lseek(fd, 0, SEEK_SET) == 0;
    memset(odd, 0, 16);
    ok = ok && read(fd, odd, 16) == 16 && odd[0] == 'z' && odd[15] == 'z';
    if (fd >= 0)
        close(fd);
    row("files.unaligned_buffer", ok, "ok=%d", ok);

    struct statvfs vfs {};
    ok = statvfs(workDir, &vfs) == 0 && vfs.f_bsize > 0 && vfs.f_blocks > 0;
    row("files.statvfs", ok, "bsize=%lu free_mib=%llu", static_cast<unsigned long>(vfs.f_bsize),
        static_cast<unsigned long long>(vfs.f_bavail) * vfs.f_bsize >> 20);

    bool unlinked = unlink(a.c_str()) != 0 && unlink(b.c_str()) == 0;
    row("files.unlink", unlinked && stat(b.c_str(), &st) != 0, "ok=%d", unlinked);

    // pread and pwrite leave the position where it was. Without them in the link the row is skipped.
    fd = open(b.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0666);
    char got[4] = {};
    ok = fd >= 0 && writeAll(fd, "0123456789", 10) && lseek(fd, 3, SEEK_SET) == 3;
    ok = ok && pread(fd, got, 4, 6) == 4 && !memcmp(got, "6789", 4) && lseek(fd, 0, SEEK_CUR) == 3;
    ok = ok && pwrite(fd, "ab", 2, 1) == 2 && lseek(fd, 0, SEEK_CUR) == 3 && pread(fd, got, 4, 0) == 4 && !memcmp(got, "0ab3", 4);
    if (fd >= 0)
        close(fd);
    unlink(b.c_str());
    row("files.pread_pwrite", ok, "ok=%d", ok);
}

namespace {

void* returnArgument(void* argument)
{
    return reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(argument) + 1);
}

int gDestroyed;
void destroyKey(void*)
{
    __atomic_add_fetch(&gDestroyed, 1, __ATOMIC_SEQ_CST);
}
pthread_key_t gKey;
void* useKey(void*)
{
    pthread_setspecific(gKey, &gDestroyed);
    return nullptr;
}

pthread_mutex_t gMutex = PTHREAD_MUTEX_INITIALIZER;
long gCounter;
void* bump(void*)
{
    for (int i = 0; i < 5000; ++i) {
        pthread_mutex_lock(&gMutex);
        ++gCounter;
        pthread_mutex_unlock(&gMutex);
    }
    return nullptr;
}

pthread_mutex_t gWaitMutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t gWaitCond = PTHREAD_COND_INITIALIZER;
bool gReady;
void* signalLater(void*)
{
    usleep(20000);
    pthread_mutex_lock(&gWaitMutex);
    gReady = true;
    pthread_cond_signal(&gWaitCond);
    pthread_mutex_unlock(&gWaitMutex);
    return nullptr;
}

int gOnceRuns;
void onceBody() { ++gOnceRuns; }
pthread_once_t gOnce = PTHREAD_ONCE_INIT;

timespec afterMs(long ms)
{
    timespec ts {};
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += (ms % 1000) * 1000000L;
    ts.tv_sec += ms / 1000 + ts.tv_nsec / 1000000000L;
    ts.tv_nsec %= 1000000000L;
    return ts;
}

}

void runThreadRows(Emit emit)
{
    gEmit = emit;
    pthread_t thread;
    void* result = nullptr;
    int made = pthread_create(&thread, nullptr, returnArgument, reinterpret_cast<void*>(41));
    int joined = made == 0 ? pthread_join(thread, &result) : -1;
    row("threads.create_join", made == 0 && joined == 0 && result == reinterpret_cast<void*>(42), "create=%d join=%d", made, joined);

    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    int sized = pthread_attr_setstacksize(&attributes, 256 * 1024);
    made = pthread_create(&thread, &attributes, returnArgument, nullptr);
    joined = made == 0 ? pthread_join(thread, nullptr) : -1;
    pthread_attr_destroy(&attributes);
    row("threads.stack_attr", sized == 0 && made == 0 && joined == 0, "setstacksize=%d create=%d join=%d", sized, made, joined);

    gDestroyed = 0;
    int keyed = pthread_key_create(&gKey, destroyKey);
    bool ok = keyed == 0;
    if (ok) {
        for (int i = 0; i < 3 && ok; ++i)
            ok = pthread_create(&thread, nullptr, useKey, nullptr) == 0 && pthread_join(thread, nullptr) == 0;
        pthread_setspecific(gKey, nullptr);
        ok = ok && !pthread_getspecific(gKey);
        pthread_key_delete(gKey);
    }
    row("threads.keys", ok && gDestroyed == 3, "key_create=%d destructors=%d of 3", keyed, gDestroyed);

    pthread_t workers[4];
    gCounter = 0;
    int started = 0;
    for (auto& worker : workers)
        started += pthread_create(&worker, nullptr, bump, nullptr) == 0;
    for (int i = 0; i < started; ++i)
        pthread_join(workers[i], nullptr);
    row("threads.mutex", started == 4 && gCounter == 20000, "threads=%d count=%ld of 20000", started, gCounter);

    pthread_mutex_lock(&gWaitMutex);
    timespec deadline = afterMs(50);
    double begin = nowMs();
    int waited = 0;
    while (waited != ETIMEDOUT && waited != EINVAL)
        waited = pthread_cond_timedwait(&gWaitCond, &gWaitMutex, &deadline);
    double elapsed = nowMs() - begin;
    pthread_mutex_unlock(&gWaitMutex);
    row("threads.cond_timedwait", waited == ETIMEDOUT && elapsed >= 45 && elapsed < 150, "ret=%d asked=50ms took=%.1fms", waited, elapsed);

    gReady = false;
    made = pthread_create(&thread, nullptr, signalLater, nullptr);
    pthread_mutex_lock(&gWaitMutex);
    deadline = afterMs(2000);
    begin = nowMs();
    waited = 0;
    while (!gReady && waited == 0)
        waited = pthread_cond_timedwait(&gWaitCond, &gWaitMutex, &deadline);
    elapsed = nowMs() - begin;
    pthread_mutex_unlock(&gWaitMutex);
    if (made == 0)
        pthread_join(thread, nullptr);
    row("threads.cond_signal", gReady, "ret=%d woke_after=%.1fms asked=20ms", waited, elapsed);

    pthread_once(&gOnce, onceBody);
    pthread_once(&gOnce, onceBody);
    row("threads.once", gOnceRuns == 1, "runs=%d", gOnceRuns);
}

void runTimeRows(Emit emit)
{
    gEmit = emit;
    time_t now = time(nullptr);
    timespec real {}, other {};
    int got = clock_gettime(CLOCK_REALTIME, &real);
    row("time.realtime", got == 0 && now > 1577836800 && labs(real.tv_sec - now) < 2, "time=%lld clock_gettime=%d",
        static_cast<long long>(now), got);

    timespec first {}, second {};
    clock_gettime(CLOCK_MONOTONIC, &first);
    usleep(10000);
    clock_gettime(CLOCK_MONOTONIC, &second);
    double gap = (second.tv_sec - first.tv_sec) * 1000.0 + (second.tv_nsec - first.tv_nsec) / 1e6;
    row("time.monotonic", gap >= 9 && gap < 100, "10ms sleep measured %.2fms", gap);

    // A clock id nothing defines has to fail with EINVAL.
    int rc = clock_gettime(static_cast<clockid_t>(99), &other);
    row("time.unknown_clock", rc == -1 && errno == EINVAL, "ret=%d errno=%d", rc, rc ? errno : 0);

    tm local {};
    time_t at = 1782864000; // 2026-07-01 00:00 UTC, northern summer
    bool ok = localtime_r(&at, &local) != nullptr;
    tm winter {};
    time_t wt = 1767225600; // 2026-01-01
    localtime_r(&wt, &winter);
    row("time.localtime", ok && local.tm_year == 126, "july 00:00 UTC is hour %d isdst=%d, jan 00:00 UTC is hour %d isdst=%d", local.tm_hour,
        local.tm_isdst, winter.tm_hour, winter.tm_isdst);

    // Short sleeps: never early, and the mean says what a frame loop can count on.
    struct { const char* name; long ns; } sleeps[] = { { "time.nanosleep_1ms", 1000000 }, { "time.nanosleep_100us", 100000 } };
    for (auto& s : sleeps) {
        double least = 1e9, total = 0, worst = 0;
        const int rounds = 20;
        for (int i = 0; i < rounds; ++i) {
            timespec request { 0, s.ns }, remaining {};
            double started = nowMs();
            nanosleep(&request, &remaining);
            double took = nowMs() - started;
            least = took < least ? took : least;
            total += took;
            worst = took > worst ? took : worst;
        }
        double asked = s.ns / 1e6;
        row(s.name, least >= asked * 0.9 && total / rounds < asked * 10 + 1, "asked=%.1fms min=%.2f mean=%.2f max=%.2f", asked, least, total / rounds, worst);
    }
    {
        timespec request { 0, 1000000 };
        double started = nowMs();
        int rc = nanosleep(&request, nullptr);
        double took = nowMs() - started;
        row("time.nanosleep_null_rem", rc == 0 && took >= 0.9, "rc=%d took=%.2fms", rc, took);
    }
}

namespace {

bool waitFor(int fd, bool forWrite, int ms)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    timeval timeout { ms / 1000, (ms % 1000) * 1000 };
    return select(fd + 1, forWrite ? nullptr : &set, forWrite ? &set : nullptr, nullptr, &timeout) > 0;
}

sockaddr_in loopback(uint16_t port)
{
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return address;
}

uint16_t boundPort(int fd)
{
    sockaddr_in address {};
    socklen_t length = sizeof(address);
    return getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length) == 0 ? ntohs(address.sin_port) : 0;
}

struct Echo {
    int listener;
    int received;
};

void* echoOnce(void* argument)
{
    auto* echo = static_cast<Echo*>(argument);
    if (!waitFor(echo->listener, false, 3000))
        return nullptr;
    int client = accept(echo->listener, nullptr, nullptr);
    if (client < 0)
        return nullptr;
    char buffer[16];
    if (waitFor(client, false, 3000)) {
        ssize_t got = recv(client, buffer, sizeof(buffer), 0);
        if (got > 0) {
            echo->received = static_cast<int>(got);
            send(client, buffer, got, 0);
        }
    }
    close(client);
    return nullptr;
}

}

void runSocketRows(Emit emit)
{
    gEmit = emit;
    int listener = -1;
    sockaddr_in address = loopback(0);
    bool tcp_wanted = wanted("sockets.tcp_loopback");
    if (tcp_wanted)
        listener = socket(AF_INET, SOCK_STREAM, 0);
    bool bound = listener >= 0 && bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0
        && listen(listener, 2) == 0;
    int bind_errno = errno;
    uint16_t port = bound ? boundPort(listener) : 0;
    if (!tcp_wanted) {
    } else if (!bound || !port) {
        row("sockets.tcp_loopback", false, "listen=%d errno=%d port=%u", bound, bind_errno, port);
    } else {
        Echo echo { listener, 0 };
        pthread_t server;
        bool serving = pthread_create(&server, nullptr, echoOnce, &echo) == 0;
        int client = socket(AF_INET, SOCK_STREAM, 0);
        int flags = fcntl(client, F_GETFL, 0);
        bool nonblocking = flags >= 0 && fcntl(client, F_SETFL, flags | O_NONBLOCK) == 0;
        sockaddr_in target = loopback(port);
        int connected = connect(client, reinterpret_cast<sockaddr*>(&target), sizeof(target));
        int connect_errno = errno;
        bool up = connected == 0 || (nonblocking && waitFor(client, true, 3000));
        char reply[16] {};
        ssize_t got = -1;
        if (up && send(client, "ping", 4, 0) == 4 && waitFor(client, false, 3000))
            got = recv(client, reply, sizeof(reply), 0);
        close(client);
        if (serving)
            pthread_join(server, nullptr);
        row("sockets.tcp_loopback", got == 4 && !memcmp(reply, "ping", 4), "connect=%d(errno %d) server_got=%d echoed=%zd", connected,
            connected ? connect_errno : 0, echo.received, got);
    }
    if (listener >= 0)
        close(listener);

    bool udp_wanted = wanted("sockets.udp_loopback");
    int one = udp_wanted ? socket(AF_INET, SOCK_DGRAM, 0) : -1, two = udp_wanted ? socket(AF_INET, SOCK_DGRAM, 0) : -1;
    address = loopback(0);
    bool ready = one >= 0 && two >= 0 && bind(one, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
    uint16_t udp_port = ready ? boundPort(one) : 0;
    sockaddr_in to = loopback(udp_port);
    ssize_t sent = udp_port ? sendto(two, "dgram", 5, 0, reinterpret_cast<sockaddr*>(&to), sizeof(to)) : -1;
    int send_errno = errno;
    char datagram[16] {};
    ssize_t received = sent == 5 && waitFor(one, false, 2000) ? recvfrom(one, datagram, sizeof(datagram), 0, nullptr, nullptr) : -1;
    if (udp_wanted)
        row("sockets.udp_loopback", received == 5 && !memcmp(datagram, "dgram", 5), "port=%u sendto=%zd(errno %d) recvfrom=%zd", udp_port, sent,
        sent < 0 ? send_errno : 0, received);

    // select and poll on low handles, with one of the two readable.
    if (one >= 0 && two >= 0 && udp_port) {
        sendto(two, "x", 1, 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
        usleep(20000);
        fd_set set;
        FD_ZERO(&set);
        FD_SET(one, &set);
        FD_SET(two, &set);
        timeval timeout { 1, 0 };
        int nfds = (one > two ? one : two) + 1;
        int selected = select(nfds, &set, nullptr, nullptr, &timeout);
        int select_errno = errno;
        row("sockets.select_low", selected == 1 && FD_ISSET(one, &set), "fds=%d,%d ret=%d(errno %d)", one, two, selected, selected < 0 ? select_errno : 0);
        pollfd polled[2] = { { one, POLLIN, 0 }, { two, POLLIN, 0 } };
        int polls = poll(polled, 2, 1000);
        int poll_errno = errno;
        row("sockets.poll_low", polls == 1 && (polled[0].revents & POLLIN), "ret=%d(errno %d) revents=%x,%x", polls, polls < 0 ? poll_errno : 0, polled[0].revents, polled[1].revents);
    } else {
        skip("sockets.select_low", "no udp pair");
        skip("sockets.poll_low", "no udp pair");
    }
    if (one >= 0)
        close(one);
    if (two >= 0)
        close(two);

    // Many handles: open sockets until the process runs out, then ask select and poll about the
    // highest handle and all of them. The count is the process limit the status page cites. The
    // console stops at 32 sockets a process, the ones the app already has included, with EMFILE,
    // so a clean EMFILE past 16 passes too.
    if (wanted("sockets.count")) {
        std::vector<int> many;
        int last_errno = 0;
        for (int i = 0; i < 70; ++i) {
            int fd = socket(AF_INET, SOCK_DGRAM, 0);
            if (fd < 0) {
                last_errno = errno;
                break;
            }
            many.push_back(fd);
        }
        int highest = -1;
        for (int fd : many)
            highest = fd > highest ? fd : highest;
        bool limited = many.size() >= 70 || (last_errno == EMFILE && many.size() >= 16);
        row("sockets.count", limited, "opened=%zu of 70 stop_errno=%d highest_handle=%d", many.size(), last_errno, highest);
        if (highest >= 0 && highest < FD_SETSIZE) {
            fd_set set;
            FD_ZERO(&set);
            FD_SET(highest, &set);
            timeval timeout { 0, 0 };
            int selected = select(highest + 1, &set, nullptr, nullptr, &timeout);
            row("sockets.select_high", selected >= 0, "handle=%d ret=%d errno=%d", highest, selected, selected < 0 ? errno : 0);
        } else {
            skip("sockets.select_high", highest < 0 ? "no sockets" : "handle past FD_SETSIZE");
        }
        if (many.size() >= 2) {
            std::vector<pollfd> list;
            for (int fd : many)
                list.push_back({ fd, POLLIN, 0 });
            int polls = poll(list.data(), list.size(), 0);
            row("sockets.poll_many", polls >= 0, "fds=%zu ret=%d errno=%d", list.size(), polls, polls < 0 ? errno : 0);
        } else {
            skip("sockets.poll_many", "fewer than 2 sockets");
        }
        for (int fd : many)
            close(fd);
    } else {
        skip("sockets.select_high", "on the skip list with sockets.count");
        skip("sockets.poll_many", "on the skip list with sockets.count");
    }

    if (wanted("sockets.getaddrinfo_literal")) {
    addrinfo hints {}, *found = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICHOST;
    int looked = getaddrinfo("127.0.0.1", "80", &hints, &found);
    bool right = looked == 0 && found && found->ai_family == AF_INET
        && reinterpret_cast<sockaddr_in*>(found->ai_addr)->sin_addr.s_addr == htonl(INADDR_LOOPBACK)
        && ntohs(reinterpret_cast<sockaddr_in*>(found->ai_addr)->sin_port) == 80;
    row("sockets.getaddrinfo_literal", right, "ret=%d", looked);
    if (found)
        freeaddrinfo(found);
    }

    if (!wanted("fcntl.socket_nonblock"))
        return;
    int tcp = socket(AF_INET, SOCK_STREAM, 0);
    int flags = fcntl(tcp, F_GETFL, 0);
    int set_flags = fcntl(tcp, F_SETFL, flags | O_NONBLOCK);
    int after = fcntl(tcp, F_GETFL, 0);
    row("fcntl.socket_nonblock", set_flags == 0 && after >= 0 && (after & O_NONBLOCK), "getfl=%d setfl=%d after=%x errno=%d", flags, set_flags, after, set_flags ? errno : 0);
    int cloexec = fcntl(tcp, F_SETFD, FD_CLOEXEC);
    row("fcntl.socket_cloexec", cloexec == 0, "ret=%d errno=%d", cloexec, cloexec ? errno : 0);
    if (tcp >= 0)
        close(tcp);
}

void runEntropyRows(Emit emit)
{
    gEmit = emit;
    unsigned char a[32] {}, b[32] {};
    int first = getentropy(a, sizeof(a)), second = getentropy(b, sizeof(b));
    int zeros = 0;
    for (unsigned char byte : a)
        zeros += byte == 0;
    row("entropy.getentropy", first == 0 && second == 0 && memcmp(a, b, sizeof(a)) && zeros < 8, "ret=%d,%d differ=%d zero_bytes=%d",
        first, second, memcmp(a, b, sizeof(a)) != 0, zeros);
}

void runLinkRows(Emit emit)
{
    gEmit = emit;
    char name[80];
    for (const LinkEntry* entry = posixprobeLinkTable; entry->name; ++entry) {
        snprintf(name, sizeof(name), "link.%s", entry->name);
        if (entry->present)
            emit(name, "pass", "present at link");
        else
            emit(name, "skip", "missing at link");
    }
}

}
