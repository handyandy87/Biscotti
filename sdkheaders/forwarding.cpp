// Code that reaches the measurements and test hooks through Biscotti.h builds with BISCOTTI_WITH_INTERNAL.

#define BISCOTTI_WITH_INTERNAL

#include "Biscotti.h"

int main()
{
    void (*check)(const std::function<void(const std::string&)>&) = Biscotti::checkThreadSuspend;
    Biscotti::ThreadStops (*stops)() = Biscotti::threadStops;
    return static_cast<int>(Biscotti::playerHealth.playing.load()) + (check ? 0 : 1) + (stops ? 0 : 1);
}
