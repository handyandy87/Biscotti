// The saved calibration's file step, on a temp folder. make calibration-file-test runs it.

#include "CalibrationFile.h"
#include "ReplacementFiles.h"
#include "WiimoteCalibrate.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

using namespace Present;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static void put(const std::string& path, const char* text)
{
    FILE* file = fopen(path.c_str(), "w");
    fputs(text, file);
    fclose(file);
}

static bool exists(const std::string& path)
{
    return access(path.c_str(), F_OK) == 0;
}

int main()
{
    std::string folder = std::string(getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp") + "/calibration-file-XXXXXX";
    if (!mkdtemp(folder.data()))
        return 1;
    std::string dir = folder;
    std::string path = dir + "/wiimote-calibration.txt";
    std::string text;

    CHECK(!readCalibrationText(path, text));

    CHECK(writeCalibrationText(path, "one\n"));
    CHECK(exists(path) && !exists(path + ".new"));
    CHECK(readCalibrationText(path, text) && text == "one\n");

    CHECK(writeCalibrationText(path, "two\n"));
    CHECK(readCalibrationText(path, text) && text == "two\n");

    // The gap: the old file removed, the rename not done.
    remove(path.c_str());
    put(path + ".new", "three\n");
    CHECK(readCalibrationText(path, text) && text == "three\n");

    // The next save finishes the job and the leftover is gone.
    CHECK(writeCalibrationText(path, "four\n"));
    CHECK(!exists(path + ".new"));
    CHECK(readCalibrationText(path, text) && text == "four\n");

    // The main file wins over a stale leftover.
    put(path + ".new", "stale\n");
    CHECK(readCalibrationText(path, text) && text == "four\n");
    remove((path + ".new").c_str());

    // A write that can't start leaves no temp file and the old one alone.
    std::string missing = dir + "/none/wiimote-calibration.txt";
    CHECK(!writeCalibrationText(missing, "x\n"));
    CHECK(!exists(missing + ".new"));
    CHECK(readCalibrationText(path, text) && text == "four\n");

    remove(path.c_str());
    put(path + ".new", "-0.7,0.7,-0.5,0.5\n");
    CHECK(Biscotti::recoverAndPurgeReplacementFiles(dir, { "wiimote-calibration.txt.new" }) == 0);
    CHECK(readCalibrationText(path, text) && text == "-0.7,0.7,-0.5,0.5\n");
    WiimoteCalibration calibration;
    CHECK(wiimoteCalibrationParse(text, calibration));
    put(path + ".new", "stale\n");
    CHECK(Biscotti::recoverAndPurgeReplacementFiles(dir, { "wiimote-calibration.txt.new" }) == 1);
    CHECK(readCalibrationText(path, text) && text == "-0.7,0.7,-0.5,0.5\n");
    remove(path.c_str());
    put(path + ".new", "garbage\n");
    CHECK(Biscotti::recoverAndPurgeReplacementFiles(dir, { "wiimote-calibration.txt.new" }) == 0);
    CHECK(readCalibrationText(path, text) && text == "garbage\n" && !wiimoteCalibrationParse(text, calibration));
    remove(path.c_str());
    rmdir(folder.c_str());
    if (failures) {
        std::printf("calibration-file-test: %d failed\n", failures);
        return 1;
    }
    std::printf("calibration-file-test: all passed\n");
    return 0;
}
