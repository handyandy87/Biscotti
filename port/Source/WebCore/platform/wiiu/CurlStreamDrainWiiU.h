// Reads a stream until it has nothing more, not once per select() wakeup, so data the TLS library
// holds where select() can't see it doesn't wait for the next packet. Plain C++, so the Mac test
// checks it.
//
// receive(bytes) does one read and returns Data (bytes is set), Again (nothing left), Closed (the
// server ended it) or Failed. deliver(bytes) takes each chunk. Stops at maxRounds so a fast sender
// can't hold the thread, and before any read while the backlog, if given, is full. drainTurn is one
// pass of the worker loop for a stream: a drain cut at the cap or held leaves records in the library,
// so the next turn drains again without waiting for select().
//
// StreamBacklog counts the bytes a stream has posted to the engine thread that it hasn't taken. Past
// its budget the stream holds its reads, so the socket's window fills and the peer waits, instead of
// the engine thread's queue growing while it's stalled. Each chunk carries a ticket that gives its
// bytes back when the task holding it is destroyed, run or not.

#pragma once

#include <atomic>
#include <cstddef>
#include <memory>

namespace WebCore {

enum class StreamRead { Data, Again, Closed, Failed };

enum class StreamDrain { Empty, Closed, Failed, Capped, Held };

class StreamBacklog {
public:
    explicit StreamBacklog(size_t budget)
        : m_budget(budget)
    {
    }

    size_t pending() const { return m_pending.load(); }
    bool full() const { return m_pending.load() >= m_budget; }

    class Ticket {
    public:
        Ticket() = default;
        Ticket(std::shared_ptr<StreamBacklog> backlog, size_t bytes)
            : m_backlog(std::move(backlog))
            , m_bytes(bytes)
        {
            m_backlog->m_pending += bytes;
        }
        Ticket(Ticket&& other)
            : m_backlog(std::move(other.m_backlog))
            , m_bytes(other.m_bytes)
        {
        }
        Ticket(const Ticket&) = delete;
        Ticket& operator=(const Ticket&) = delete;
        Ticket& operator=(Ticket&&) = delete;
        ~Ticket()
        {
            if (m_backlog)
                m_backlog->m_pending -= m_bytes;
        }

    private:
        std::shared_ptr<StreamBacklog> m_backlog;
        size_t m_bytes { 0 };
    };

private:
    const size_t m_budget;
    std::atomic<size_t> m_pending { 0 };
};

template<typename Receive, typename Deliver>
StreamDrain drainStream(Receive&& receive, Deliver&& deliver, unsigned maxRounds, const StreamBacklog* backlog = nullptr)
{
    for (unsigned round = 0; round < maxRounds; ++round) {
        if (backlog && backlog->full())
            return StreamDrain::Held;
        size_t bytes = 0;
        switch (receive(bytes)) {
        case StreamRead::Again:
            return StreamDrain::Empty;
        case StreamRead::Failed:
            return StreamDrain::Failed;
        case StreamRead::Closed:
            deliver(static_cast<size_t>(0));
            return StreamDrain::Closed;
        case StreamRead::Data:
            deliver(bytes);
            break;
        }
    }
    return StreamDrain::Capped;
}

// again is the stream's own flag. It is set when the turn stops at the cap or is held, and cleared
// by any other result. readable is what select() said for the socket.
template<typename Receive, typename Deliver>
StreamDrain drainTurn(bool readable, bool& again, Receive&& receive, Deliver&& deliver, unsigned maxRounds,
    const StreamBacklog* backlog = nullptr)
{
    if (!readable && !again)
        return StreamDrain::Empty;
    StreamDrain result = drainStream(receive, deliver, maxRounds, backlog);
    again = result == StreamDrain::Capped || result == StreamDrain::Held;
    return result;
}

}
