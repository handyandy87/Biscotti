// An app's boot pictures on the screens before anything else starts: the wuhb's TV and GamePad
// boot images, shipped in /vol/content as boot-tv.png and boot-drc.png, drawn as the first frame
// and held under the app's frames until one has something on the screen.
//
// Internal.

#pragma once

#include "Screen.h"

namespace Present {

// Reads the two PNGs and hands them to screen.showBootImage(). Once, right after screen.start(), on
// the thread that draws. A file that is missing or won't decode leaves that screen waiting for its
// first content. Returns whether any screen shows its picture.
bool showBootPictures(Screen& screen, const char* tvPng = "/vol/content/boot-tv.png", const char* gamePadPng = "/vol/content/boot-drc.png");

} // namespace Present
