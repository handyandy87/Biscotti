#pragma once

// WTF's Lock, Locker and MetaAllocator, as far as ExecutableAllocatorWiiU.cpp uses them. The lock
// isn't recursive, like WTF::Lock, and a thread taking it twice ends the test instead of parking
// forever. The allocator takes its own lock in addFreshFreeSpace and allocate, like the real one.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>
#include <mutex>
#include <thread>
#include <unistd.h>

class Lock {
public:
    void lock()
    {
        if (m_owner == std::this_thread::get_id()) {
            fprintf(stderr, "Lock::lock: this thread holds it already, a WTF::Lock parks here forever\n");
            _exit(3);
        }
        m_mutex.lock();
        m_owner = std::this_thread::get_id();
    }
    void unlock()
    {
        m_owner = { };
        m_mutex.unlock();
    }
    bool isLocked() const { return m_owner != std::thread::id { }; }

private:
    std::mutex m_mutex;
    std::thread::id m_owner;
};

class AbstractLocker { };

template<typename T>
class Locker : public AbstractLocker {
public:
    explicit Locker(T& lock)
        : m_lock(lock)
    {
        m_lock.lock();
    }
    ~Locker() { m_lock.unlock(); }
    Locker(const Locker&) = delete;
    Locker& operator=(const Locker&) = delete;

private:
    T& m_lock;
};

template<typename T> using RefPtr = std::shared_ptr<T>;

template<typename T>
class NeverDestroyed {
public:
    NeverDestroyed() { new (m_storage) T(); }
    operator T&() { return *reinterpret_cast<T*>(m_storage); }

private:
    alignas(T) unsigned char m_storage[sizeof(T)];
};

namespace WTF {

class MetaAllocatorHandle {
public:
    MetaAllocatorHandle(uint8_t* start, size_t size)
        : m_start(start)
        , m_size(size)
    {
    }
    uint8_t* start() const { return m_start; }
    size_t sizeInBytes() const { return m_size; }

private:
    uint8_t* m_start;
    size_t m_size;
};

class MetaAllocator {
public:
    using FreeSpacePtr = void*;

    MetaAllocator(Lock& lock, size_t granule)
        : m_lock(lock)
        , m_granule(granule)
    {
    }
    virtual ~MetaAllocator() = default;

    RefPtr<MetaAllocatorHandle> allocate(size_t size)
    {
        Locker locker { m_lock };
        size_t rounded = (size + m_granule - 1) / m_granule * m_granule;
        if (!rounded || rounded > static_cast<size_t>(m_end - m_next))
            return nullptr;
        auto handle = std::make_shared<MetaAllocatorHandle>(m_next, rounded);
        m_next += rounded;
        m_bytesAllocated += rounded;
        return handle;
    }

    size_t bytesAllocated() { return m_bytesAllocated; }

    bool isInAllocatedMemory(const AbstractLocker&, void* address)
    {
        auto* a = static_cast<uint8_t*>(address);
        return a >= m_start && a < m_next;
    }

protected:
    void addFreshFreeSpace(void* start, size_t size)
    {
        Locker locker { m_lock };
        m_start = m_next = static_cast<uint8_t*>(start);
        m_end = m_start + size;
    }

    virtual FreeSpacePtr allocateNewSpace(size_t& numPages) = 0;
    virtual void notifyNeedPage(void*, size_t) = 0;
    virtual void notifyPageIsFree(void*, size_t) = 0;

private:
    Lock& m_lock;
    size_t m_granule;
    uint8_t* m_start { nullptr };
    uint8_t* m_next { nullptr };
    uint8_t* m_end { nullptr };
    size_t m_bytesAllocated { 0 };
};

} // namespace WTF
