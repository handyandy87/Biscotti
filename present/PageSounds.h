// AppSounds for a page in a Biscotti::View: taps hit-tested by the engine, so any page's links,
// buttons and cursor: pointer elements give TouchOn, Decide and Cancel with no script of its own;
// keys the page used give Select, Enter and Back; and window.wiiu.sound plays and mutes them by
// name. The touch calls go before the View gets the same touch, so the hit test sees the page
// the finger saw.
//
// Provisional.

#pragma once

#include "AppSounds.h"
#include "Biscotti.h"

#include <string>
#include <vector>

namespace Present {

// The page keys that make sounds, by the engine key an app sends for a button. Media and browser
// keys have cues of their own on the page and stay silent.
inline PageKey pageKeyFor(Biscotti::Key key)
{
    switch (key) {
    case Biscotti::Key::Up:
        return PageKey::Up;
    case Biscotti::Key::Down:
        return PageKey::Down;
    case Biscotti::Key::Left:
        return PageKey::Left;
    case Biscotti::Key::Right:
        return PageKey::Right;
    case Biscotti::Key::Enter:
        return PageKey::Enter;
    case Biscotti::Key::Escape:
        return PageKey::Back;
    case Biscotti::Key::PageUp:
        return PageKey::PageUp;
    case Biscotti::Key::PageDown:
        return PageKey::PageDown;
    default:
        return PageKey::Other;
    }
}

class PageSounds : public Biscotti::Sounds {
public:
    explicit PageSounds(AppSounds& sounds)
        : m_sounds(sounds)
    {
    }

    std::vector<std::string> names() override
    {
        std::vector<std::string> names;
        for (const UiActionName& action : kUiActions)
            names.push_back(action.name);
        return names;
    }
    bool play(const std::string& name) override { return m_sounds.play(name); }
    bool play(const std::string& name, const std::string& target, int channel) override
    {
        return m_sounds.play(name, pageSoundRoute(target, channel));
    }
    uint8_t speakers() override { return m_sounds.speakers(); }
    void setMuted(bool muted) override { m_sounds.setMuted(muted); }

    void touchDown(Biscotti::View& view, int x, int y)
    {
        if (m_sounds.on())
            m_sounds.touchDown(view.pressableAt(x, y), x, y);
    }
    // Only while a press is held, so a drag over plain text costs no hit tests.
    void touchMove(Biscotti::View& view, int x, int y)
    {
        if (m_sounds.on() && m_sounds.holding())
            m_sounds.touchMove(view.pressableAt(x, y), x, y);
    }
    void touchUp(Biscotti::View& view, int x, int y)
    {
        if (m_sounds.on())
            m_sounds.touchUp(view.pressableAt(x, y), x, y);
    }
    void key(PageKey key, bool used) { m_sounds.key(key, used); }
    void key(Biscotti::Key key, bool used) { m_sounds.key(pageKeyFor(key), used); }

private:
    AppSounds& m_sounds;
};

} // namespace Present
