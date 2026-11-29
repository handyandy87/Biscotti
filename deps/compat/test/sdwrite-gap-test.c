/*
 * sdwrite.c's stop with a job that comes in while the last pass runs. The writer never starts, so
 * jobs queue with no thread, and a step hook queues a second save from inside the first one's file
 * calls once the pass has run long enough to stop taking more, which is the gap between stop's last pass and its switch to running jobs inline.
 */

#include "wiiucompat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char first[512], second[512];
static int queuedSecond;

static void queueSecond(void)
{
    if (queuedSecond)
        return;
    queuedSecond = 1;
    // Past the pass's take-more window, so the second save isn't picked up by the same pass.
    usleep(300000);
    wiiu_writer_save(second, "late", 4);
}

static int exists(const char* path)
{
    struct stat info;
    return !stat(path, &info);
}

int main(void)
{
    char directory[256];
    snprintf(directory, sizeof(directory), "%s/sdwrite-gap-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(directory)) {
        perror("mkdtemp");
        return 1;
    }
    snprintf(first, sizeof(first), "%s/first.dat", directory);
    snprintf(second, sizeof(second), "%s/second.dat", directory);
    wiiu_writer_save(first, "early", 5);
    wiiu_save_file_step_hook(queueSecond);
    wiiu_writer_stop_for(1000);
    wiiu_save_file_step_hook(NULL);
    int failures = 0;
    if (!exists(first)) {
        fprintf(stderr, "FAIL the queued save didn't land\n");
        ++failures;
    }
    if (!queuedSecond || !exists(second)) {
        fprintf(stderr, "FAIL a save queued during stop's last pass was lost\n");
        ++failures;
    }
    char command[600];
    snprintf(command, sizeof(command), "rm -rf '%s'", directory);
    if (system(command))
        fprintf(stderr, "couldn't remove %s\n", directory);
    if (failures)
        return 1;
    printf("sdwrite-gap-test passed\n");
    return 0;
}
