// A test app's last loop on the console, from the end of its run until ProcUI says the app is
// going, with a watch on it. EndOfRun.h has the decisions.

#pragma once

#include <functional>
#include <string>

namespace Media {

// draw is the app's black frame on both screens, log its log. Returns once WHBProcIsRunning says
// the app is going. Meanwhile a thread on each core at priority 1 counts every 100 ms and looks
// at the loop and the other cores' counts, and the first to see one stop logs it.
void waitToLeave(const std::function<void()>& draw, const std::function<void(const std::string&)>& log);

} // namespace Media
