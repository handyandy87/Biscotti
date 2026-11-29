// What a coded picture's header says about it, for any video codec: its type and whether later
// pictures refer to it.

#pragma once

namespace Media {

struct PictureKind {
    // A picture header was there and its type read.
    bool found { false };
    // Later pictures may be predicted from this one. A picture that isn't can be left out, since
    // nothing refers to it.
    bool reference { true };
    // H.264's IDR, which starts the stream over.
    bool idr { false };
    // 'I', 'P' or 'B', 'S' for H.264's SP and SI, 0 when not found.
    char type { 0 };
};

} // namespace Media
