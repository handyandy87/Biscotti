// posixprobe: one check per row of the POSIX status page, run on the console. Each row logs
// "posixprobe: <row> <pass|fail|skip> <detail>" to the system log and the screen, and to
// sd:/wiiu/posixprobe/results.txt. A row that hangs can't be told from a slow one, so every wait in
// Rows.cpp has a deadline. After the last row it prints a summary, and 5 s later goes back to the
// menu. HOME ends it sooner. Nothing is written outside sd:/wiiu/posixprobe.

#include "Probe.h"

#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <sysapp/launch.h>
#include <whb/log.h>
#include <whb/log_console.h>
#include <whb/proc.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace {

const char* const kDir = "/vol/external01/wiiu/posixprobe";
constexpr int kRunnerPriority = 18;

FILE* resultsFile;
std::mutex logLock;
std::vector<std::string> pendingLines;
std::atomic<bool> finished { false };
std::atomic<bool> quitting { false };
int passes, failures, skips;

void emit(const char* row, const char* status, const char* detail)
{
    char line[320];
    snprintf(line, sizeof(line), "posixprobe: %s %s %s", row, status, detail);
    OSReport("%s\n", line);
    {
        std::lock_guard<std::mutex> locker(logLock);
        pendingLines.push_back(line + 12);
    }
    if (resultsFile) {
        fprintf(resultsFile, "%s\n", line);
        fflush(resultsFile);
    }
    if (status[0] == 'p')
        ++passes;
    else if (status[0] == 'f')
        ++failures;
    else
        ++skips;
}

int runRows(int, const char**)
{
    // Rows named in skip.txt don't run.
    if (FILE* skips = fopen((std::string(kDir) + "/skip.txt").c_str(), "r")) {
        char names[1024] {};
        size_t got = fread(names, 1, sizeof(names) - 1, skips);
        names[got] = 0;
        fclose(skips);
        posixprobe::setSkipList(names);
    }
    std::string work = std::string(kDir) + "/work";
    posixprobe::runFileRows(work.c_str(), emit);
    posixprobe::runThreadRows(emit);
    posixprobe::runTimeRows(emit);
    posixprobe::runSocketRows(emit);
    posixprobe::runEntropyRows(emit);
    posixprobe::runLinkRows(emit);
    char summary[64];
    snprintf(summary, sizeof(summary), "pass=%d fail=%d skip=%d", passes, failures, skips);
    emit("summary", "pass", summary);
    emit("done", "pass", "");
    // Closing is what makes the card's file whole; the app may sit until HOME.
    fclose(resultsFile);
    resultsFile = nullptr;
    finished = true;
    return 0;
}

}

int main(int, char**)
{
    WHBProcInit();
    WHBLogConsoleInit();

    mkdir("/vol/external01/wiiu", 0777);
    mkdir(kDir, 0777);
    resultsFile = fopen((std::string(kDir) + "/results.txt").c_str(), "w");
    OSReport("posixprobe: %s\n", resultsFile ? "writing results.txt" : "can't write results.txt");

    static OSThread thread;
    constexpr uint32_t kStack = 256 * 1024;
    void* stack = memalign(16, kStack);
    bool started = stack
        && OSCreateThread(&thread, runRows, 0, nullptr, static_cast<uint8_t*>(stack) + kStack, kStack, kRunnerPriority,
            OS_THREAD_ATTRIB_AFFINITY_CPU1);
    if (started)
        OSResumeThread(&thread);
    else
        OSReport("posixprobe: couldn't start the runner thread\n");

    unsigned idle = 0;
    OSTime doneAt = 0;
    bool leaving = false;
    while (WHBProcIsRunning()) {
        bool changed = false;
        {
            std::lock_guard<std::mutex> locker(logLock);
            for (auto& line : pendingLines)
                WHBLogPrint(line.c_str());
            changed = !pendingLines.empty();
            pendingLines.clear();
        }
        if (changed || !(idle++ % 20))
            WHBLogConsoleDraw();
        if (finished && !doneAt)
            doneAt = OSGetTime();
        if (doneAt && !leaving && OSGetTime() - doneAt > static_cast<OSTime>(OSSecondsToTicks(5))) {
            leaving = true;
            SYSLaunchMenu();
        }
        OSSleepTicks(OSMillisecondsToTicks(50));
    }

    quitting = true;
    if (started) {
        for (int i = 0; i < 200 && !finished; ++i)
            OSSleepTicks(OSMillisecondsToTicks(50));
        if (finished)
            OSJoinThread(&thread, nullptr);
    }
    if (resultsFile)
        fclose(resultsFile);
    WHBLogConsoleFree();
    WHBProcShutdown();
    return 0;
}
