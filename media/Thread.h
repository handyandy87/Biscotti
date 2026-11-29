// A thread with a stack of the size asked for, which std::thread can't be given, and on the
// console a core of its own choosing too, since a Cafe OS thread can't move itself to another
// core once it runs. The body runs once; join() waits for it, and the destructor joins too.
//
// Internal.

#pragma once

#include <cstddef>
#include <cstdlib>
#include <functional>

#ifdef __WIIU__
#include <coreinit/thread.h>
#include <malloc.h>
#include <wiiucompat.h>
#else
#include <pthread.h>
#include <string>
#endif

namespace Media {

// A thread's core and priority from libwiiucompat's placement table, by the row's key. Core is 0, 1
// or 2, -1 for any and -2 for the creator's. Neither means anything on the Mac.
struct Placement {
    int core { -1 };
    int priority { 16 };
};

inline Placement placed(const char* key)
{
    Placement placement;
#ifdef __WIIU__
    wiiu_thread_place(key, &placement.core, &placement.priority);
#else
    (void)key;
#endif
    return placement;
}

class Thread {
public:
    Thread() = default;
    ~Thread() { join(); }

    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;

    // core is 0, 1 or 2 on the console, -1 for any and -2 for the creator's; priority is Cafe OS's,
    // lower runs first. Both are only for the console.
    bool start(size_t stackSize, std::function<void()>&& body, int core = -1, int priority = 16, const char* name = nullptr)
    {
        join();
        m_body = std::move(body);
#ifdef __WIIU__
        m_stack = static_cast<uint8_t*>(memalign(16, stackSize));
        if (!m_stack)
            return false;
        auto attributes = static_cast<OSThreadAttributes>(wiiu_thread_affinity(core));
        m_running = OSCreateThread(&m_thread, run, 1, reinterpret_cast<char*>(this), m_stack + stackSize, stackSize, priority, attributes);
        if (!m_running) {
            free(m_stack);
            m_stack = nullptr;
            return false;
        }
        if (name)
            OSSetThreadName(&m_thread, name);
        OSResumeThread(&m_thread);
#else
        (void)core;
        (void)priority;
        if (name && failName() == name)
            return false;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, stackSize);
        m_running = !pthread_create(&m_thread, &attributes, run, this);
        pthread_attr_destroy(&attributes);
#endif
        return m_running;
    }

    bool start(size_t stackSize, std::function<void()>&& body, Placement placement, const char* name)
    {
        return start(stackSize, std::move(body), placement.core, placement.priority, name);
    }

    void join()
    {
        if (!m_running)
            return;
#ifdef __WIIU__
        OSJoinThread(&m_thread, nullptr);
        free(m_stack);
        m_stack = nullptr;
#else
        pthread_join(m_thread, nullptr);
#endif
        m_running = false;
    }

    bool running() const { return m_running; }

#ifndef __WIIU__
    // On the Mac, starts of the thread with this name fail, for tests.
    static std::string& failName()
    {
        static std::string name;
        return name;
    }
#endif

    // The OSThread on the console, for tracing, and nullptr on the Mac.
    void* native()
    {
#ifdef __WIIU__
        return &m_thread;
#else
        return nullptr;
#endif
    }

private:
#ifdef __WIIU__
    static int run(int, const char** self)
    {
        reinterpret_cast<Thread*>(const_cast<char**>(self))->m_body();
        return 0;
    }

    OSThread m_thread { };
    uint8_t* m_stack { nullptr };
#else
    static void* run(void* self)
    {
        static_cast<Thread*>(self)->m_body();
        return nullptr;
    }

    pthread_t m_thread { };
#endif
    std::function<void()> m_body;
    bool m_running { false };
};

} // namespace Media
