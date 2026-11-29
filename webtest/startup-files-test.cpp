// The engine start's ICU read and font stub files on the Mac. make startup-files-test runs it.

#include "StartupFiles.h"
#include "ReplacementFiles.h"

#include <cstdio>
#include <cstring>
#include <pthread.h>
#include <string>
#include <unistd.h>

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("FAIL line %d: %s\n", __LINE__, #condition);              \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

static double fakeClock()
{
    static double now = 0;
    now += 7;
    return now;
}

static std::string writeTemp(const char* name, const std::string& bytes)
{
    std::string path = std::string(getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp") + "/startup-files-test-" + std::to_string(getpid()) + name;
    FILE* file = fopen(path.c_str(), "wb");
    fwrite(bytes.data(), 1, bytes.size(), file);
    fclose(file);
    return path;
}

static void* readOnThread(void* argument)
{
    Biscotti::readICUData(*static_cast<Biscotti::ICURead*>(argument), fakeClock);
    return nullptr;
}

int main()
{
    std::string contents(100000, 'x');
    for (size_t i = 0; i < contents.size(); ++i)
        contents[i] = static_cast<char>(i * 31);
    auto icu = writeTemp("-icu.dat", contents);

    Biscotti::ICURead read;
    read.path = icu;
    Biscotti::readICUData(read, fakeClock);
    CHECK(read.error.empty());
    CHECK(read.size == static_cast<long>(contents.size()));
    CHECK(read.data && !memcmp(read.data, contents.data(), contents.size()));
    CHECK(reinterpret_cast<uintptr_t>(read.data) % 16 == 0);
    CHECK(read.readMs == 7);
    free(read.data);

    // The same read from another thread, which is how the engine start runs it.
    Biscotti::ICURead threaded;
    threaded.path = icu;
    pthread_t thread;
    CHECK(!pthread_create(&thread, nullptr, readOnThread, &threaded));
    pthread_join(thread, nullptr);
    CHECK(threaded.data && threaded.size == static_cast<long>(contents.size()));
    CHECK(!memcmp(threaded.data, contents.data(), contents.size()));
    free(threaded.data);

    Biscotti::ICURead missing;
    missing.path = icu + ".nope";
    Biscotti::readICUData(missing, fakeClock);
    CHECK(!missing.data);
    CHECK(missing.error == "none at " + missing.path);

    auto empty = writeTemp("-empty.dat", "");
    Biscotti::ICURead nothing;
    nothing.path = empty;
    Biscotti::readICUData(nothing, fakeClock);
    CHECK(!nothing.data);
    CHECK(nothing.error == "couldn't read " + empty);

    // The font stub: written, then current in stub mode and stale in full-copy mode.
    auto font = writeTemp("-font.ttf", std::string(5000, 'f'));
    CHECK(Biscotti::fontFileCurrent(font, false, 5000));
    CHECK(!Biscotti::fontFileCurrent(font, true, 5000));
    CHECK(Biscotti::writeFontStub(font));
    CHECK(Biscotti::fontFileCurrent(font, true, 5000));
    CHECK(!Biscotti::fontFileCurrent(font, false, 5000));
    CHECK(Biscotti::kFontStubSize > 0);
    CHECK(!Biscotti::fontFileCurrent(font + ".nope", true, 5000));
    CHECK(!Biscotti::writeFontStub("/nonexistent-folder/font.ttf"));

    std::string pattern = std::string(getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp") + "/replacement-files-XXXXXX";
    CHECK(mkdtemp(pattern.data()));
    auto put = [&](const char* name, const char* bytes = "kept bytes") {
        FILE* file = fopen((pattern + "/" + name).c_str(), "wb");
        CHECK(file);
        if (file) {
            fputs(bytes, file);
            fclose(file);
        }
    };
    auto exists = [&](const char* name) { return !access((pattern + "/" + name).c_str(), F_OK); };
    put("1.png.part");
    put("2.png.part");
    put("1.png");
    put("other.txt");
    put("emote-recent.txt.part");
    CHECK(!mkdir((pattern + "/folder.part").c_str(), 0700));
    CHECK(Biscotti::purgePartFiles(pattern) == 3);
    CHECK(!exists("1.png.part") && !exists("2.png.part") && !exists("emote-recent.txt.part"));
    CHECK(exists("1.png") && exists("other.txt") && exists("folder.part"));
    CHECK(Biscotti::purgePartFiles(pattern) == 0);
    CHECK(Biscotti::purgePartFiles(pattern + "/absent") == 0);
    put("emote-recent.txt.part");
    put("user.part");
    CHECK(Biscotti::purgeReplacementFiles(pattern, { "emote-recent.txt.part" }) == 0);
    CHECK(exists("emote-recent.txt.part") && !exists("emote-recent.txt"));
    CHECK(Biscotti::recoverAndPurgeReplacementFiles(pattern, { "emote-recent.txt.part" }) == 0);
    CHECK(exists("emote-recent.txt") && !exists("emote-recent.txt.part"));
    put("emote-recent.txt.part", "stale");
    CHECK(Biscotti::recoverAndPurgeReplacementFiles(pattern, { "emote-recent.txt.part" }) == 1);
    CHECK(exists("emote-recent.txt") && !exists("emote-recent.txt.part"));
    put("compat.log.new", "garbage");
    CHECK(Biscotti::recoverAndPurgeReplacementFiles(pattern, { "compat.log.new" }) == 0);
    CHECK(exists("compat.log") && !exists("compat.log.new"));
    CHECK(exists("user.part") && exists("1.png") && exists("other.txt"));
    put("wiimote-calibration.txt.new");
    CHECK(!chmod(pattern.c_str(), 0500));
    CHECK(Biscotti::purgePartFiles(pattern) == 0 && exists("user.part"));
    CHECK(Biscotti::recoverAndPurgeReplacementFiles(pattern, { "wiimote-calibration.txt.new" }) == 0);
    CHECK(exists("wiimote-calibration.txt.new") && !exists("wiimote-calibration.txt"));
    CHECK(!chmod(pattern.c_str(), 0000));
    DIR* denied = opendir(pattern.c_str());
    CHECK(!denied);
    if (denied)
        closedir(denied);
    CHECK(Biscotti::purgePartFiles(pattern) == 0);
    CHECK(!chmod(pattern.c_str(), 0700));
    CHECK(exists("user.part"));
    unlink((pattern + "/1.png").c_str());
    unlink((pattern + "/other.txt").c_str());
    unlink((pattern + "/user.part").c_str());
    unlink((pattern + "/emote-recent.txt").c_str());
    unlink((pattern + "/compat.log").c_str());
    unlink((pattern + "/wiimote-calibration.txt.new").c_str());
    rmdir((pattern + "/folder.part").c_str());
    CHECK(!rmdir(pattern.c_str()));

    unlink(icu.c_str());
    unlink(empty.c_str());
    unlink(font.c_str());
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("startup files ok\n");
    return 0;
}
