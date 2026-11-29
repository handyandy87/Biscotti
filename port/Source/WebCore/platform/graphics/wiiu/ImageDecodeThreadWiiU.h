// One thread that decodes big image frames for every page, on core 0 below the player's threads and
// the paint workers, so the engine thread only hands them over and takes them back.
// WEBKIT_IMAGE_DECODE_THREAD=0 turns it off, and every frame decodes where it's drawn again.

#pragma once

#include <atomic>
#include <wtf/Function.h>
#include <wtf/Seconds.h>

namespace WebCore::ImageDecodeThread {

using Job = Function<void(Seconds waited)>;

bool isOn();
const char* describe();

// Frames this big decode on the thread when it's on.
bool decodesOnThread(unsigned width, unsigned height);

// Runs the job on the decoder thread, starting it the first time. False when the thread is off or
// stopped, or couldn't be made, and the caller keeps the job. Once dropped is set, the next post
// takes the job out unrun and destroys it on the posting thread; the job has to keep dropped alive.
bool post(Job&, const std::atomic<bool>* dropped = nullptr);

// Decodes still waiting, for the log.
size_t waiting();

// At shutdown, on the engine thread: drops what's waiting and gives the running decode a moment.
void stop();

} // namespace WebCore::ImageDecodeThread
