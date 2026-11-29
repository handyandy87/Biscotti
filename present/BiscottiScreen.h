// The TV and the GamePad for a native app: a clear color and layers on each screen, drawn in the
// order they were added, and a frame call that puts them up at vsync. A layer is a picture of its
// own size at a place on its screen, with a Biscotti::Canvas (Biscotti2D.h) to draw on, so moving
// one or changing its opacity costs no drawing, and drawing on one sends the GPU only the rows that
// changed. It sits over Present::Screen, which an app can still reach for video, the system
// keyboard and the rest.
//
// Everything runs on the thread that runs ProcUI's loop, BiscottiApp's frame hook, where GX2
// belongs. A frame:
//
//   screen.beginFrame();
//   layer->canvas().fillRect(...);
//   screen.endFrame();
//
// Drawing between endFrame and the next beginFrame is fine too, since endFrame waits for the GPU to
// finish with the layers.
//
// Provisional.

#pragma once

#include "Biscotti2D.h"

#include <cstdint>
#include <memory>

namespace Present {
class Screen;
}

namespace Biscotti {

// Provisional.
enum class Display : uint8_t {
    TV,
    GamePad,
};

class Screen;

// Provisional.
class Layer {
public:
    ~Layer();

    // Provisional.
    Display display() const;
    Box box() const;

    // Where its top left goes on its screen, from the next frame on. It can run past the edges.
    // Provisional.
    void moveTo(int x, int y);
    // From the next frame on. Provisional.
    void setVisible(bool);
    void setOpacity(float);
    bool visible() const;

    // The layer's pixels, transparent until drawn on. Provisional.
    Canvas& canvas();

    struct State;

private:
    explicit Layer(std::unique_ptr<State>);
    std::unique_ptr<State> m_state;
    friend class Screen;
};

class Screen {
public:
    // Provisional.
    Screen();
    ~Screen();

    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    // Sets up GX2 and both screens. False with the reason in error() when it can't. Provisional.
    bool start();
    const char* error() const;

    // The TV's size is 1280x720 on 720p and 1080p sets, where the scaler takes it the rest of the way,
    // with PRESENT_TV_1080P=1 too, and 854x480 or 640x480 on 480p ones. The GamePad's is always 854x480. Provisional.
    int width(Display) const;
    int height(Display) const;

    // What shows where no layer covers, 0xRRGGBBAA with the alpha left out. Black until set.
    // Provisional.
    void setClearColor(Display, Color);

    // A new layer on a screen, over the ones before it, box in the screen's pixels. It holds its
    // own memory, width times height times 4 bytes. nullptr when there's no room or the box is
    // empty. Provisional.
    Layer* addLayer(Display, const Box&);
    // Takes it off and frees it. Provisional.
    void removeLayer(Layer*);

    // A frame. beginFrame notes the time; endFrame hands what the layers changed to the GPU, puts
    // the frame up at the next vsync and waits for it to finish. endFrame does nothing while the
    // HOME menu has the display, and says whether it drew. Provisional.
    void beginFrame();
    bool endFrame();

    // Milliseconds from the last beginFrame to the end of the drawing before its endFrame went to
    // the GPU, and from one endFrame to the next. Provisional.
    double drawMs() const;
    double frameMs() const;

    // The screen underneath, for video, the system keyboard and the rest. Provisional.
    Present::Screen& present();

    struct State;

private:
    std::unique_ptr<State> m_state;
};

} // namespace Biscotti
