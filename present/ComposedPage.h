// A page something draws on the GPU, a compositing View's, handed to the screen as its PageSource.
// The thread that draws hands over each new texture with the video box, and the screen's frames
// take the latest. What each frame says about the GPU being done with a texture goes back to the
// drawing thread, which passes it on (View::textureShown) before it draws again.
//
// publish(nullptr) doesn't take the page away from a screen that has it, which goes on drawing the
// texture it last took. So a View that goes while the screen runs goes one of two ways. Either the
// next View's texture gets published, and the old View goes once a frame has said it showed that
// one and everything said before has gone to the old View: frames say what they showed in order,
// so by then none still reads the old textures. Or the screen lets go of the page
// (Screen::setPageSource(nullptr), on its thread between frames), and once that's back no frame
// reads them, since each frame waits for its own GPU work. A ComposedPage the screen takes again
// needs publish(nullptr) first, or its first frame takes the texture from before.

#pragma once

#include "Screen.h"
#include "Biscotti.h"

#include <functional>
#include <mutex>
#include <utility>
#include <vector>

namespace Present {

class ComposedPage final : public PageSource {
public:
    // The engine's share of screen's GPU, for Biscotti::startCompositing: the screen's GPU lock,
    // with the engine as a holder of its own.
    static Biscotti::GPU engineGPU(Screen&);

    // From the thread that draws, after each new texture: the texture, the video box in its pixels
    // or nullptr for none, and the 0xRRGGBB that fills the box until there's video.
    void publish(const GX2Texture*, const Rect* video, uint32_t videoColor);

    // From the thread that draws, before it draws again: each frame's texture and the GX2 timestamp
    // the GPU is done with it at, in the order the frames came.
    void takeShown(const std::function<void(const GX2Texture*, OSTime)>&);

    bool pageFrame(PageFrame&) override;
    void pageShown(const GX2Texture*, OSTime) override;

private:
    std::mutex m_lock;
    PageFrame m_latest;
    std::vector<std::pair<const GX2Texture*, OSTime>> m_shown;
};

} // namespace Present
