// The image decode thread's queue and size rule on the Mac, with std::thread in place of the
// decoder thread, then the landing rule and the draw watch, and a model of one card's picture
// going through the queue. make decode-queue-test runs it, and make decode-queue-tsan runs it
// under ThreadSanitizer.

#include "ImageDecodeQueueWiiU.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace WebCore::ImageDecodePolicy;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

struct StdPlatform {
    std::mutex mutex;
    std::condition_variable_any work;

    void lock() { mutex.lock(); }
    void unlock() { mutex.unlock(); }
    void waitWork() { work.wait(mutex); }
    void signalWork() { work.notify_all(); }
    void sleepMilliseconds(unsigned milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); }
    double now()
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
};

using Job = std::function<void(double)>;
using DecodeQueue = Queue<StdPlatform, Job>;

// What the engine thread gets back: jobs that ran, in order, and what each waited.
struct Results {
    std::mutex mutex;
    std::vector<int> order;
    std::vector<double> waits;
};

static Job recordJob(Results& results, int id, unsigned sleepMilliseconds = 0)
{
    return [&results, id, sleepMilliseconds](double waited) {
        if (sleepMilliseconds)
            std::this_thread::sleep_for(std::chrono::milliseconds(sleepMilliseconds));
        std::lock_guard<std::mutex> lock(results.mutex);
        results.order.push_back(id);
        results.waits.push_back(waited);
    };
}

static void waitFor(Results& results, size_t count)
{
    for (int i = 0; i < 2000; ++i) {
        {
            std::lock_guard<std::mutex> lock(results.mutex);
            if (results.order.size() >= count)
                return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void sizeRuleKeepsIconsInline()
{
    CHECK(!decodesOnThread(50 * 50));
    CHECK(!decodesOnThread(414 * 233));
    CHECK(decodesOnThread(540 * 304));
    CHECK(decodesOnThread(832 * 1109));
    CHECK(decodesOnThread(smallestThreadedPixels));
    CHECK(!decodesOnThread(smallestThreadedPixels - 1));
}

static void runsInOrderAndSaysTheWait()
{
    StdPlatform platform;
    DecodeQueue queue(platform);
    Results results;
    std::thread thread([&] { queue.run(); });

    // The first one holds the thread, so the rest wait behind it.
    for (int id = 0; id < 5; ++id) {
        Job job = recordJob(results, id, id ? 0 : 30);
        CHECK(queue.post(job));
    }
    waitFor(results, 5);
    {
        std::lock_guard<std::mutex> lock(results.mutex);
        CHECK(results.order == (std::vector<int> { 0, 1, 2, 3, 4 }));
        CHECK(results.waits.size() == 5);
        if (results.waits.size() == 5) {
            CHECK(results.waits[0] >= 0 && results.waits[0] < 0.025);
            CHECK(results.waits[1] >= 0.025);
        }
    }
    CHECK(queue.waiting() == 0);

    auto stopped = queue.stop(1);
    CHECK(stopped.dropped.empty());
    CHECK(stopped.idle);
    thread.join();
}

static void stopHandsBackWhatNeverRan()
{
    StdPlatform platform;
    DecodeQueue queue(platform);
    Results results;
    std::atomic<bool> started { false };
    std::thread thread([&] { queue.run(); });

    Job slow = [&](double) {
        started = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    };
    CHECK(queue.post(slow));
    for (int id = 1; id <= 3; ++id) {
        Job job = recordJob(results, id);
        CHECK(queue.post(job));
    }
    while (!started)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(queue.waiting() == 3);

    auto stopped = queue.stop(1);
    CHECK(stopped.dropped.size() == 3);
    CHECK(stopped.idle);
    {
        std::lock_guard<std::mutex> lock(results.mutex);
        CHECK(results.order.empty());
    }

    // After stop the caller keeps the job.
    bool ran = false;
    Job late = [&](double) { ran = true; };
    CHECK(!queue.post(late));
    CHECK(late != nullptr);
    thread.join();
    CHECK(!ran);
}

static void stopGivesUpOnALongDecode()
{
    StdPlatform platform;
    DecodeQueue queue(platform);
    std::atomic<bool> started { false };
    std::atomic<bool> finish { false };
    std::thread thread([&] { queue.run(); });

    Job stuck = [&](double) {
        started = true;
        while (!finish)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    };
    CHECK(queue.post(stuck));
    while (!started)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    auto stopped = queue.stop(0.02);
    CHECK(!stopped.idle);
    finish = true;
    thread.join();
}

// What a job holds goes when it's done, before the next one runs.
static void jobsLetGoOfWhatTheyHold()
{
    StdPlatform platform;
    DecodeQueue queue(platform);
    std::thread thread([&] { queue.run(); });

    auto held = std::make_shared<int>(7);
    std::weak_ptr<int> watch = held;
    std::atomic<int> ran { 0 };
    Job job = [held = std::move(held), &ran](double) { ran += *held; };
    CHECK(queue.post(job));
    for (int i = 0; i < 2000 && (ran != 7 || !watch.expired()); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(ran == 7);
    CHECK(watch.expired());

    queue.stop(1);
    thread.join();
}

// Posts from one thread while the decoder thread runs, many times over, for ThreadSanitizer.
static void manyPostsFromTheEngineThread()
{
    StdPlatform platform;
    DecodeQueue queue(platform);
    std::atomic<int> sum { 0 };
    std::thread thread([&] { queue.run(); });

    for (int i = 1; i <= 500; ++i) {
        Job job = [i, &sum](double) { sum += i; };
        CHECK(queue.post(job));
    }
    for (int i = 0; i < 2000 && sum != 125250; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(sum == 125250);

    auto stopped = queue.stop(1);
    CHECK(stopped.dropped.empty());
    thread.join();
}

// Two rows of eight card pictures posted as the engine thread would, the second while the first
// is still decoding: they run in the order posted and each waits at least as long as the one
// before it, less the time between their posts.
static void twoRowsOfCardsRunInOrder()
{
    StdPlatform platform;
    DecodeQueue queue(platform);
    Results results;
    std::thread thread([&] { queue.run(); });

    for (int id = 0; id < 8; ++id) {
        Job job = recordJob(results, id, 5);
        CHECK(queue.post(job));
    }
    waitFor(results, 2);
    for (int id = 8; id < 16; ++id) {
        Job job = recordJob(results, id, 5);
        CHECK(queue.post(job));
    }
    waitFor(results, 16);
    {
        std::lock_guard<std::mutex> lock(results.mutex);
        std::vector<int> expected;
        for (int id = 0; id < 16; ++id)
            expected.push_back(id);
        CHECK(results.order == expected);
        if (results.waits.size() == 16) {
            for (int id = 1; id < 8; ++id)
                CHECK(results.waits[id] >= results.waits[id - 1]);
            for (int id = 9; id < 16; ++id)
                CHECK(results.waits[id] >= results.waits[id - 1]);
            // The last card of the first row waited for the seven ahead of it.
            CHECK(results.waits[7] >= 0.03);
        }
    }
    CHECK(queue.waiting() == 0);
    auto stopped = queue.stop(1);
    CHECK(stopped.dropped.empty());
    thread.join();
}

static void landingRule()
{
    Landed landed;
    CHECK(land(landed) == Landing::Finish);

    landed = { };
    landed.current = false;
    CHECK(land(landed) == Landing::Drop);

    landed = { };
    landed.firstInLine = false;
    CHECK(land(landed) == Landing::Drop);

    // Empty with all the data there when it was posted: a picture that can't be decoded, and the
    // image says so without anyone painting again.
    landed = { };
    landed.hasImage = false;
    CHECK(land(landed) == Landing::Finish);

    // Empty on part of the data, and the rest hasn't come: the rest's arrival tells the clients.
    landed.allDataWhenPosted = false;
    landed.allDataNow = false;
    CHECK(land(landed) == Landing::Finish);

    landed.allDataNow = true;
    CHECK(land(landed) == Landing::FinishAndRedraw);

    // A frame decoded on part of the data is a partial frame, which the image tells about itself.
    landed.hasImage = true;
    CHECK(land(landed) == Landing::Finish);

    // A decode that belongs to a stopped queue never redraws anything.
    landed.hasImage = false;
    landed.current = false;
    CHECK(land(landed) == Landing::Drop);
}

static void drawWatchReportsWhatIsntDrawn()
{
    DrawWatch<int> watch;
    std::vector<std::pair<int, double>> reported;
    auto report = [&](int key, double since) { reported.push_back({ key, since }); };

    CHECK(watch.told(1, 10));
    CHECK(watch.told(2, 10.5));
    CHECK(watch.told(1, 10.2));
    CHECK(watch.size() == 2);

    watch.overdue(11.1, report);
    CHECK(reported.empty());

    // Told again at 10.2, so 1 is overdue from 11.2.
    watch.overdue(11.3, report);
    CHECK(reported.size() == 1 && reported[0].first == 1);

    CHECK(watch.drawn(2));
    CHECK(!watch.drawn(2));
    watch.overdue(20, report);
    CHECK(reported.size() == 1);
    CHECK(watch.empty());

    for (int key = 0; key < static_cast<int>(DrawWatch<int>::mostWatched); ++key)
        CHECK(watch.told(key, 30));
    CHECK(!watch.told(1000, 30));
    CHECK(watch.told(3, 30.5));
}

// One card picture on the engine thread, with WebKit's rules for an async decode as the image and
// its client follow them, and the real queue on a std::thread for the decoder thread. The data is
// the first chunk alone (the size is known, no rows decode yet) or all of it.
struct Card {
    enum class Rule { WithRedraw, Before };
    explicit Card(Rule rule)
        : rule(rule)
        , queue(platform)
        , thread([this] { queue.run(); })
    {
    }
    ~Card()
    {
        queue.stop(1);
        thread.join();
    }

    Rule rule;
    StdPlatform platform;
    DecodeQueue queue;
    std::thread thread;

    // What the decoder has, read on the decoder thread.
    std::atomic<bool> allData { false };

    // callOnMainThread.
    std::mutex inboxMutex;
    std::deque<std::function<void()>> inbox;

    // Engine thread only.
    std::deque<int> decodeQueue;
    int nextRequest { 0 };
    int ticket { 0 };
    bool frame { false };
    bool clientWaiting { false };
    bool repaintWanted { false };
    bool drawn { false };
    unsigned posts { 0 };

    size_t landed()
    {
        std::lock_guard<std::mutex> lock(inboxMutex);
        return inbox.size();
    }

    // The client paints: the frame if there is one, or it asks for a decode unless one is
    // pending, and waits either way.
    void paint()
    {
        if (frame) {
            drawn = true;
            return;
        }
        clientWaiting = true;
        if (!decodeQueue.empty())
            return;
        int request = nextRequest++;
        decodeQueue.push_back(request);
        bool allDataWhenPosted = allData;
        int postedTicket = ticket;
        ++posts;
        Job job = [this, request, allDataWhenPosted, postedTicket](double) {
            bool hasImage = allData;
            std::lock_guard<std::mutex> lock(inboxMutex);
            inbox.push_back([this, request, hasImage, allDataWhenPosted, postedTicket] { land(request, hasImage, allDataWhenPosted, postedTicket); });
        };
        CHECK(queue.post(job));
    }

    void land(int request, bool hasImage, bool allDataWhenPosted, int postedTicket)
    {
        Landed landed;
        landed.current = postedTicket == ticket;
        landed.firstInLine = !decodeQueue.empty() && decodeQueue.front() == request;
        landed.hasImage = hasImage;
        landed.allDataWhenPosted = allDataWhenPosted;
        landed.allDataNow = allData;
        Landing landing = land(landed);
        if (rule == Rule::Before && landing == Landing::FinishAndRedraw)
            landing = Landing::Finish;
        if (landing == Landing::Drop)
            return;
        decodeQueue.pop_front();
        if (hasImage) {
            frame = true;
            if (clientWaiting)
                repaintWanted = true;
            clientWaiting = false;
        } else if (landing == Landing::FinishAndRedraw && clientWaiting)
            repaintWanted = true;
    }

    static Landing land(const Landed& landed) { return WebCore::ImageDecodePolicy::land(landed); }

    // The load finishes: the image gets the rest and every client is told to paint.
    void restArrives()
    {
        allData = true;
        repaintWanted = true;
    }

    // The image's work queue stops and is made again, as when its decoded data goes.
    void remakeWorkQueue()
    {
        decodeQueue.clear();
        ++ticket;
    }

    // What the engine thread does until nothing's left: callbacks, then a paint when one is wanted.
    void settle()
    {
        for (int idle = 0; idle < 50;) {
            std::function<void()> next;
            {
                std::lock_guard<std::mutex> lock(inboxMutex);
                if (!inbox.empty()) {
                    next = std::move(inbox.front());
                    inbox.pop_front();
                }
            }
            if (next) {
                next();
                idle = 0;
                continue;
            }
            if (repaintWanted) {
                repaintWanted = false;
                paint();
                idle = 0;
                continue;
            }
            ++idle;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    void waitLanded(size_t count)
    {
        for (int i = 0; i < 2000 && landed() < count; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
};

// The decode runs on the first chunk and comes back empty, the rest of the data comes, and the
// paint that brings finds the decode still pending, all before the decode's callback lands.
static void runLateData(Card& card)
{
    card.paint();
    card.waitLanded(1);
    card.restArrives();
    card.repaintWanted = false;
    card.paint();
    card.settle();
}

static void lateDataLeftTheCardBlankBefore()
{
    Card card(Card::Rule::Before);
    runLateData(card);
    CHECK(!card.drawn);
    CHECK(card.posts == 1);
    CHECK(card.clientWaiting);
}

static void lateDataGetsDrawnWithTheRedraw()
{
    Card card(Card::Rule::WithRedraw);
    runLateData(card);
    CHECK(card.drawn);
    CHECK(card.posts == 2);
    CHECK(!card.clientWaiting);
    CHECK(card.decodeQueue.empty());
}

// The same hand-offs the other way round, which were fine before and stay fine.
static void otherOrdersGetDrawn()
{
    for (auto rule : { Card::Rule::Before, Card::Rule::WithRedraw }) {
        // The empty decode lands before the rest comes, so the rest's paint asks again.
        {
            Card card(rule);
            card.paint();
            card.settle();
            CHECK(!card.drawn);
            card.restArrives();
            card.settle();
            CHECK(card.drawn);
            CHECK(card.posts == 2);
        }
        // The rest comes before the decode runs, behind a slow one, so the decode has it all.
        {
            Card card(rule);
            std::atomic<bool> hold { true };
            Job slow = [&](double) {
                while (hold)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
            };
            CHECK(card.queue.post(slow));
            card.paint();
            card.restArrives();
            card.repaintWanted = false;
            card.paint();
            hold = false;
            card.settle();
            CHECK(card.drawn);
            CHECK(card.posts == 1);
        }
        // All the data from the start.
        {
            Card card(rule);
            card.allData = true;
            card.paint();
            card.settle();
            CHECK(card.drawn);
            CHECK(card.posts == 1);
        }
    }
}

// A decode posted just before the image's work queue is made again lands on the new one's line,
// and has to leave that line's decode alone.
static void aDecodeFromTheOldQueueLeavesTheNewOneAlone()
{
    Card card(Card::Rule::WithRedraw);
    card.allData = true;
    std::atomic<bool> hold { true };
    Job slow = [&](double) {
        while (hold)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    };
    CHECK(card.queue.post(slow));
    card.paint();
    card.remakeWorkQueue();
    card.paint();
    CHECK(card.posts == 2);
    CHECK(card.decodeQueue.size() == 1);
    hold = false;
    card.waitLanded(2);
    card.settle();
    CHECK(card.drawn);
    CHECK(card.decodeQueue.empty());
}

// A dropped job behind a slow decode leaves the queue at the next post, unrun, and what it holds
// goes on the posting thread then, not when the decoder gets to it.
static void droppedJobsLeaveAtTheNextPost()
{
    StdPlatform platform;
    DecodeQueue queue(platform);
    Results results;
    std::atomic<bool> started { false };
    std::atomic<bool> finish { false };
    std::thread thread([&] { queue.run(); });

    Job slow = [&](double) {
        started = true;
        while (!finish)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    };
    CHECK(queue.post(slow));
    while (!started)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    std::atomic<bool> dropped { false };
    std::atomic<bool> kept { false };
    auto held = std::make_shared<int>(1);
    std::weak_ptr<int> watch = held;
    std::atomic<bool> droppedRan { false };
    Job gone = [held = std::move(held), &droppedRan](double) { droppedRan = true; };
    CHECK(queue.post(gone, &dropped));
    Job stays = recordJob(results, 1);
    CHECK(queue.post(stays, &kept));
    CHECK(queue.waiting() == 2);

    dropped = true;
    CHECK(!watch.expired());
    Job next = recordJob(results, 2);
    CHECK(queue.post(next));
    CHECK(watch.expired());
    CHECK(queue.waiting() == 2);

    finish = true;
    waitFor(results, 2);
    {
        std::lock_guard<std::mutex> lock(results.mutex);
        CHECK(results.order.size() == 2 && results.order[0] == 1 && results.order[1] == 2);
    }
    CHECK(!droppedRan);
    queue.stop(1);
    thread.join();
}

int main()
{
    sizeRuleKeepsIconsInline();
    runsInOrderAndSaysTheWait();
    stopHandsBackWhatNeverRan();
    stopGivesUpOnALongDecode();
    jobsLetGoOfWhatTheyHold();
    droppedJobsLeaveAtTheNextPost();
    manyPostsFromTheEngineThread();
    twoRowsOfCardsRunInOrder();
    landingRule();
    drawWatchReportsWhatIsntDrawn();
    lateDataLeftTheCardBlankBefore();
    lateDataGetsDrawnWithTheRedraw();
    otherOrdersGetDrawn();
    aDecodeFromTheOldQueueLeavesTheNewOneAlone();
    if (failures) {
        std::printf("decode-queue-test: %d failed\n", failures);
        return 1;
    }
    std::printf("decode-queue-test: all passed\n");
    return 0;
}
