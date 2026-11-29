// The page handed from a drawing thread to the screen, in ComposedPage.h.

#include "ComposedPage.h"

namespace Present {

Biscotti::GPU ComposedPage::engineGPU(Screen& screen)
{
    // Any address of the engine's own tells it apart from the screen as a holder.
    static char engineHolder;
    Biscotti::GPU gpu;
    gpu.lock = [](void* context) { return static_cast<Screen*>(context)->lockGPU(&engineHolder); };
    gpu.unlock = [](void* context) { static_cast<Screen*>(context)->unlockGPU(); };
    gpu.available = [](void* context) { return static_cast<Screen*>(context)->gpuAvailable(); };
    gpu.context = &screen;
    return gpu;
}

void ComposedPage::publish(const GX2Texture* texture, const Rect* video, uint32_t videoColor)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_latest.texture = texture;
    m_latest.video = video && video->width > 0 && video->height > 0;
    m_latest.videoRect = m_latest.video ? *video : Rect { };
    m_latest.videoColor = videoColor;
}

void ComposedPage::takeShown(const std::function<void(const GX2Texture*, OSTime)>& shown)
{
    std::vector<std::pair<const GX2Texture*, OSTime>> taken;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        taken.swap(m_shown);
    }
    for (auto& entry : taken)
        shown(entry.first, entry.second);
}

bool ComposedPage::pageFrame(PageFrame& frame)
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (!m_latest.texture)
        return false;
    frame = m_latest;
    return true;
}

void ComposedPage::pageShown(const GX2Texture* texture, OSTime done)
{
    std::lock_guard<std::mutex> locker(m_lock);
    // Only the latest word per texture matters, so the list stays short while nobody takes it. The
    // one the screen shows now goes last, since that's what the drawing thread goes by.
    for (auto entry = m_shown.begin(); entry != m_shown.end(); ++entry) {
        if (entry->first == texture) {
            m_shown.erase(entry);
            break;
        }
    }
    m_shown.push_back({ texture, done });
}

} // namespace Present
