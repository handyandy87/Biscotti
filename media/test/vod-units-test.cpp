// Mac checks for the queue a File keeps between its reader and read(): choosing another audio track
// takes the old track's queued frames out and leaves the pictures.
//   vod-units-test

#include "VodReader.h"

#include <cstdio>

using Unit = Media::VodReader::Unit;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

Unit unit(bool video, double time)
{
    Unit made;
    made.video = video;
    made.time = time;
    return made;
}

} // namespace

int main()
{
    std::deque<Unit> queue;
    queue.push_back(unit(true, 0.00));
    queue.push_back(unit(false, 0.00));
    queue.push_back(unit(false, 0.02));
    queue.push_back(unit(true, 0.04));
    queue.push_back(unit(false, 0.04));
    size_t dropped = Media::VodReader::dropAudio(queue);
    check(dropped == 3, "the three audio frames go");
    check(queue.size() == 2 && queue[0].video && queue[1].video && queue[1].time == 0.04, "the two pictures stay in order");
    check(Media::VodReader::dropAudio(queue) == 0 && queue.size() == 2, "a queue with no audio is left alone");
    std::deque<Unit> empty;
    check(Media::VodReader::dropAudio(empty) == 0, "an empty queue is fine");
    std::deque<Unit> audioOnly;
    audioOnly.push_back(unit(false, 0));
    audioOnly.push_back(unit(false, 0.02));
    Media::VodReader::dropAudio(audioOnly);
    check(audioOnly.empty(), "an audio file's queue empties");
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
