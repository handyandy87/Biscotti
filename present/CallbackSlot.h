// A callback that one thread sets or clears while another calls it. Calls run under the slot's
// lock, so once set returns no call to the old callback is running and none starts. The callback
// must not set its own slot.

#pragma once

#include <functional>
#include <mutex>
#include <utility>

namespace Present {

template<typename Signature>
class CallbackSlot;

template<typename Result, typename... Args>
class CallbackSlot<Result(Args...)> {
public:
    using Function = std::function<Result(Args...)>;

    void set(Function function)
    {
        Function old;
        {
            std::lock_guard<std::mutex> locker(m_lock);
            old = std::exchange(m_function, std::move(function));
        }
    }

    // Runs use(callback) under the lock when one is set. Whether one was.
    template<typename Use>
    bool with(Use&& use)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (!m_function)
            return false;
        use(m_function);
        return true;
    }

private:
    std::mutex m_lock;
    Function m_function;
};

} // namespace Present
