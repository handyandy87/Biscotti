// Counts of what happens to images on their way to the screen: loads, decodes on the image decode
// thread, clients told a decode finished and whether they drew it. Every 10 s with something in it
// an images: line goes to the system log, and each failed or canceled load and each dead-looking
// event gets a line of its own, 8 per 10 s at most. Engine thread only.
//
// WEBKIT_IMAGE_TRACE unset gives counts and capped lines only at debug, 0 gives nothing, 1 gives
// every event's line with no cap. Other explicit values give capped lines.

#pragma once

#include "ImageDecodeQueueWiiU.h"
#include <wtf/Forward.h>
#include <wtf/Seconds.h>
#include <wtf/text/CString.h>

namespace WebCore {

class FragmentedSharedBuffer;
class ResourceError;
class ResourceResponse;

namespace ImageTrace {

bool isOn();
const char* describe();

void loadStarted();
void loaded();
// The line says the response's status, content type, the body's bytes and its first four, from
// data, which can be null. An HTTP error wins over decodeError, which a body that isn't an image
// sets whatever the status.
void loadFailed(const URL&, const ResourceResponse&, const ResourceError&, const FragmentedSharedBuffer* data, bool decodeError);
void loadCanceled(const URL&);

void decodePosted();
// A frame decoded where it's drawn, on the engine thread or a decoder of the image's own, from
// BitmapImageSource. Counted into the images: line as decodes in line.
void decodedInline(Seconds took, uint64_t pixels);
void decodeLanded(const CString& source, Seconds waited, Seconds took, bool hasImage, ImageDecodePolicy::Landing);

// A decode finished and the image's observer told this many of its clients. image is only a key.
void told(const void* image, const URL&, unsigned clients, bool complete);
void drawn(const void* image);
// The image is going, or has no clients left to draw it.
void forget(const void* image);

}

}
