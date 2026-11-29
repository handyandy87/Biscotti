// Cold ICU lookups make no file probes while stdio is busy and 83 writer jobs wait.
// The file mapper models contention on newlib's global sfp lock.

#include "ICUData.h"
#include "StartupFiles.h"
#include "wiiucompat.h"

#include <unicode/putil.h>
#include <unicode/ubrk.h>
#include <unicode/ucal.h>
#include <unicode/uclean.h>
#include <unicode/unum.h>
#include <unicode/ures.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <future>
#include <mutex>

static std::mutex stdioLock;
static std::mutex jobLock;
static std::condition_variable jobCondition;
static bool held;
static bool released;
static std::atomic<unsigned> fileProbes { 0 };
static std::atomic<unsigned> jobsDone { 0 };

// Both mapper symbols replace the host ICU's file mapping object when its static library links.
U_CFUNC UBool uprv_mapFile(UDataMemory*, const char* path, UErrorCode*)
{
    ++fileProbes;
    std::fprintf(stderr, "ICU file probe: %s\n", path);
    std::lock_guard<std::mutex> locker(stdioLock);
    return false;
}

U_CFUNC void uprv_unmapFile(UDataMemory*) { }

static void holdStdio(void*)
{
    std::lock_guard<std::mutex> locker(stdioLock);
    std::unique_lock<std::mutex> job(jobLock);
    held = true;
    jobCondition.notify_all();
    jobCondition.wait(job, [] { return released; });
}

static void queuedJob(void*) { ++jobsDone; }

static std::array<bool, 5> coldLookups()
{
    std::array<bool, 5> ok { };
    UErrorCode error = U_ZERO_ERROR;
    UBreakIterator* breaks = ubrk_open(UBRK_WORD, "en_US", u"hello world", 11, &error);
    ok[0] = U_SUCCESS(error) && breaks && ubrk_first(breaks) == 0 && ubrk_next(breaks) == 5;
    ubrk_close(breaks);

    error = U_ZERO_ERROR;
    UNumberFormat* number = unum_open(UNUM_DECIMAL, nullptr, 0, "en_US", nullptr, &error);
    UChar text[64];
    ok[1] = U_SUCCESS(error) && number;
    if (number)
        ok[1] = unum_format(number, 1234, text, 64, nullptr, &error) > 0 && U_SUCCESS(error) && ok[1];
    unum_close(number);

    error = U_ZERO_ERROR;
    UCalendar* date = ucal_open(u"UTC", 3, "en_US", UCAL_DEFAULT, &error);
    ok[2] = U_SUCCESS(error) && date;
    if (date) {
        ucal_setMillis(date, 0, &error);
        ok[2] = ucal_get(date, UCAL_YEAR, &error) == 1970 && U_SUCCESS(error) && ok[2];
    }
    ucal_close(date);

    error = U_ZERO_ERROR;
    UResourceBundle* fallback = ures_open(nullptr, "zz_ZZ", &error);
    ok[3] = U_SUCCESS(error) && fallback;
    ures_close(fallback);

    error = U_ZERO_ERROR;
    UDataMemory* missing = udata_open(nullptr, "res", "writer-test-missing", &error);
    ok[4] = !missing && error == U_FILE_ACCESS_ERROR;
    udata_close(missing);
    return ok;
}

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "usage: writer-test icudt70l.dat\n");
        return 2;
    }
    Biscotti::ICURead read;
    read.path = argv[1];
    Biscotti::readICUData(read, [] { return 0.0; });
    if (!read.data) {
        std::fprintf(stderr, "%s\n", read.error.c_str());
        return 2;
    }
    UErrorCode error = U_ZERO_ERROR;
    // The archive alone is the baseline, without the host install's full archive filling its gaps.
    u_setDataDirectory("");
    udata_setCommonData(read.data, &error);
    if (U_FAILURE(error)) {
        std::fprintf(stderr, "%s\n", u_errorName(error));
        return 2;
    }
    auto expected = coldLookups();
    u_cleanup();
    fileProbes = 0;
    // A nonempty directory makes ICU's default policy probe individual files, even with common data.
    u_setDataDirectory("writer-test-no-files/");
    error = U_ZERO_ERROR;
    Biscotti::installICUData(read.data, error);
    if (U_FAILURE(error)) {
        std::fprintf(stderr, "%s\n", u_errorName(error));
        return 2;
    }
    wiiu_writer_start();
    wiiu_writer_call_as("held stdio close", holdStdio, nullptr);
    for (unsigned i = 0; i < 83; ++i)
        wiiu_writer_call_as("queued", queuedJob, nullptr);
    wiiu_writer_nudge();
    bool jobStarted;
    {
        std::unique_lock<std::mutex> locker(jobLock);
        jobStarted = jobCondition.wait_for(locker, std::chrono::seconds(2), [] { return held; });
    }
    auto engine = std::async(std::launch::async, coldLookups);
    bool responsive = engine.wait_for(std::chrono::seconds(1)) == std::future_status::ready;
    bool stillQueued = jobsDone == 0;
    {
        std::lock_guard<std::mutex> locker(jobLock);
        released = true;
    }
    jobCondition.notify_all();
    bool lookupsOk = engine.get() == expected;
    wiiu_writer_flush();
    wiiu_writer_stop();
    bool drained = jobsDone == 83;
    std::printf("%s writer job started with 83 jobs behind it\n", jobStarted ? "PASS" : "FAIL");
    std::printf("%s cold ICU lookups finished while the writer held stdio and its queue waited\n",
        responsive && stillQueued ? "PASS" : "FAIL");
    std::printf("%s break, number, calendar, fallback and missing data match the archive-only baseline\n",
        lookupsOk ? "PASS" : "FAIL");
    std::printf("%s ICU file probes: %u\n", fileProbes == 0 ? "PASS" : "FAIL", fileProbes.load());
    std::printf("%s all 83 queued jobs drained on the writer\n", drained ? "PASS" : "FAIL");
    u_cleanup();
    free(read.data);
    return jobStarted && responsive && stillQueued && lookupsOk && fileProbes == 0 && drained ? 0 : 1;
}
