// The time an app spends between its RPX entry and the first line of main, in one syslog line:
//
//   launch: entry 81234 ms after boot, wut init 12 ms, static constructors 340 ms
//
// The loader's own read, inflate and relocation come before the entry, and no call tells the app
// how long they took. The link wraps __init_wut, which wut's crt0 calls first, and __eabi, which
// main calls before its body and which runs the static constructors (espresso.cmake). __eabi sets
// the small data base registers, so nothing here may live in small data: the times sit in one
// struct too big for it.
#include <coreinit/debug.h>
#include <coreinit/time.h>

void __real___init_wut(void);
void __real___eabi(void);

static struct {
    OSTime entry;
    OSTime wutDone;
    OSTime main;
} launch;

void __wrap___init_wut(void)
{
    launch.entry = OSGetSystemTime();
    __real___init_wut();
    launch.wutDone = OSGetSystemTime();
}

void __wrap___eabi(void)
{
    OSTime start = OSGetSystemTime();
    __real___eabi();
    launch.main = OSGetSystemTime();
    if (!launch.entry)
        return;
    OSReport("launch: entry %u ms after boot, wut init %u ms, static constructors %u ms\n",
        (unsigned)OSTicksToMilliseconds(launch.entry),
        (unsigned)OSTicksToMilliseconds(launch.wutDone - launch.entry),
        (unsigned)OSTicksToMilliseconds(launch.main - start));
    launch.entry = 0;
}
