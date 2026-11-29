// Checks that a stream is read until it's empty. The fake socket models a TLS library that holds
// data back: one TCP segment brings three records, select() only sees the socket, and a read hands
// over one record.
//
//   curl-stream-drain-test
//
// Exits 1 on any failure.

#include "CurlStreamDrainWiiU.h"

#include <cstdio>
#include <memory>
#include <vector>

using namespace WebCore;

namespace {

unsigned failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

struct FakeTls {
    std::vector<size_t> socketSegments; // what select() can see
    std::vector<size_t> records; // already pulled in, waiting for a read
    bool closed { false };

    bool selectSaysReadable() const { return !socketSegments.empty(); }

    StreamRead read(size_t& bytes)
    {
        if (records.empty() && !socketSegments.empty()) {
            // The library takes the whole segment off the socket and splits it into records.
            size_t total = socketSegments.front();
            socketSegments.erase(socketSegments.begin());
            while (total) {
                size_t part = total > 100 ? 100 : total;
                records.push_back(part);
                total -= part;
            }
        }
        if (records.empty())
            return closed ? StreamRead::Closed : StreamRead::Again;
        bytes = records.front();
        records.erase(records.begin());
        return StreamRead::Data;
    }
};

}

int main()
{
    {
        // The old behavior: one read per wakeup. The login reply's last records stay put, and select()
        // doesn't fire again.
        FakeTls tls;
        tls.socketSegments = { 300 };
        size_t got = 0;
        size_t bytes = 0;
        if (tls.selectSaysReadable() && tls.read(bytes) == StreamRead::Data)
            got += bytes;
        check(got == 100, "one read gives one record");
        check(!tls.selectSaysReadable(), "select() sees nothing for the records still held");
        check(tls.records.size() == 2, "two records are left unread");
    }
    {
        FakeTls tls;
        tls.socketSegments = { 300 };
        size_t got = 0;
        unsigned chunks = 0;
        auto result = drainStream([&](size_t& bytes) { return tls.read(bytes); }, [&](size_t bytes) { got += bytes; ++chunks; }, 64);
        check(result == StreamDrain::Empty, "the drain ends when the stream has nothing more");
        check(got == 300 && chunks == 3, "and every record was delivered");
        check(tls.records.empty(), "nothing is left in the library");
    }
    {
        FakeTls tls;
        auto result = drainStream([&](size_t& bytes) { return tls.read(bytes); }, [&](size_t) { check(false, "nothing to deliver"); }, 64);
        check(result == StreamDrain::Empty, "an empty stream ends the drain at once");
    }
    {
        FakeTls tls;
        tls.socketSegments = { 100 };
        tls.closed = true;
        size_t got = 0;
        unsigned zeroDelivered = 0;
        auto result = drainStream([&](size_t& bytes) { return tls.read(bytes); }, [&](size_t bytes) { got += bytes; if (!bytes) ++zeroDelivered; }, 64);
        check(result == StreamDrain::Closed && got == 100 && zeroDelivered == 1, "data before a close is delivered, then the close");
    }
    {
        size_t total = 0;
        unsigned calls = 0;
        auto result = drainStream([&](size_t& bytes) { ++calls; bytes = 10; return StreamRead::Data; }, [&](size_t bytes) { total += bytes; }, 8);
        check(result == StreamDrain::Capped && calls == 8 && total == 80, "a sender that never stops is cut at the round limit");
    }
    {
        unsigned delivered = 0;
        auto result = drainStream([&](size_t&) { return StreamRead::Failed; }, [&](size_t) { ++delivered; }, 8);
        check(result == StreamDrain::Failed && !delivered, "a failed read ends the drain");
    }
    {
        // A drain cut at the cap leaves records held in the library, and select() sees nothing for them.
        // The stream's next turns drain on their own until it's empty.
        FakeTls tls;
        tls.socketSegments = { 500 };
        size_t got = 0;
        bool again = false;
        auto receive = [&](size_t& bytes) { return tls.read(bytes); };
        auto deliver = [&](size_t bytes) { got += bytes; };
        auto result = drainTurn(tls.selectSaysReadable(), again, receive, deliver, 2);
        check(result == StreamDrain::Capped && again && got == 200, "a capped turn asks for another");
        check(!tls.selectSaysReadable(), "while select() sees nothing");
        unsigned turns = 1;
        while (again && turns < 10) {
            result = drainTurn(tls.selectSaysReadable(), again, receive, deliver, 2);
            ++turns;
        }
        check(result == StreamDrain::Empty && !again && got == 500 && turns == 3, "the next turns read the rest and stop asking");
    }
    {
        // A turn nothing asked for reads nothing.
        bool again = false;
        unsigned calls = 0;
        auto result = drainTurn(false, again, [&](size_t&) { ++calls; return StreamRead::Data; }, [](size_t) { }, 8);
        check(result == StreamDrain::Empty && !calls && !again, "no wakeup and no pending turn reads nothing");
        bool pending = true;
        result = drainTurn(false, pending, [&](size_t&) { ++calls; return StreamRead::Failed; }, [](size_t) { }, 8);
        check(result == StreamDrain::Failed && calls == 1 && !pending, "a pending turn that fails stops asking");
    }

    {
        // A fast peer and an engine thread that runs none of the posted chunks: reads stop once the
        // backlog passes its budget, then pick up the records left in the library once the chunks
        // are taken, with nothing more from select().
        FakeTls tls;
        for (int i = 0; i < 100; ++i)
            tls.socketSegments.push_back(300);
        auto backlog = std::make_shared<StreamBacklog>(1000);
        std::vector<StreamBacklog::Ticket> posted;
        size_t delivered = 0;
        bool again = false;
        auto receive = [&](size_t& bytes) { return tls.read(bytes); };
        auto deliver = [&](size_t bytes) {
            delivered += bytes;
            posted.emplace_back(backlog, bytes);
        };
        StreamDrain result = StreamDrain::Empty;
        for (int turn = 0; turn < 20; ++turn)
            result = drainTurn(tls.selectSaysReadable(), again, receive, deliver, 64, backlog.get());
        check(result == StreamDrain::Held, "a full backlog holds the stream's reads");
        check(again, "a held stream comes back next turn");
        check(backlog->pending() == 1000 && delivered == 1000, "reads stop at the budget, not past one chunk over it");
        check(!tls.records.empty(), "records stay in the library while held");
        posted.clear();
        check(backlog->pending() == 0, "taken chunks give their bytes back");
        size_t before = delivered;
        result = drainTurn(false, again, receive, deliver, 64, backlog.get());
        check(delivered > before, "a held stream reads again without select() once the backlog drains");
    }
    {
        // A ticket moved into the task gives its bytes back once, when the task goes, run or not.
        auto backlog = std::make_shared<StreamBacklog>(10);
        {
            StreamBacklog::Ticket ticket(backlog, 7);
            StreamBacklog::Ticket moved(std::move(ticket));
            check(backlog->pending() == 7, "a moved ticket counts its bytes once");
        }
        check(backlog->pending() == 0 && !backlog->full(), "a dropped task gives its bytes back");
    }

    if (failures) {
        std::fprintf(stderr, "%u failures\n", failures);
        return 1;
    }
    std::puts("curl-stream-drain-test: ok");
    return 0;
}
