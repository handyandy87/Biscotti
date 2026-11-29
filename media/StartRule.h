// When a page's <video> or <audio> may start playing, the console browser's way: nothing starts on
// its own, muted or not, and a touch or a button press the page is handling starts one. The engine
// asks at every change to playing, and WebKit asks again while one plays (data coming in, a volume
// change, the element scrolling into view).
//
// A paused element starts only under a gesture, or once a gesture has played or loaded it before:
// from then on it's unlocked for good, as the console browser's elements are, so the page's own
// controls, a new source and autoplay after that all work. One that plays stays playing through the
// checks after. The autoplay attribute, and play() from a timer or a network callback, on an element
// no gesture has touched find it paused and locked. A media document, a file opened on its own,
// plays: it has no controls, and opening it was the ask.

#pragma once

namespace Media {

struct StartRule {
    struct Ask {
        // The element is paused, so this change would start it.
        bool paused { true };
        // The page is handling a touch or a button press.
        bool gesture { false };
        // A gesture played or loaded the element before.
        bool unlocked { false };
        bool mediaDocument { false };
    };

    static bool mayPlay(const Ask& ask) { return !ask.paused || ask.gesture || ask.unlocked || ask.mediaDocument; }
};

} // namespace Media
