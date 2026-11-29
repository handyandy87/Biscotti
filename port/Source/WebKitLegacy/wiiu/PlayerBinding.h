/*
 * window.wiiu.player: a View's Player as its page sees it.
 */

#pragma once

#include "Biscotti.h"
#include <JavaScriptCore/JSBase.h>
#include <WebCore/Timer.h>
#include <wtf/MonotonicTime.h>

namespace WebCore {
class Element;
class LocalFrame;
}

namespace Biscotti {

class PlayerBinding {
public:
    explicit PlayerBinding(Player&);
    ~PlayerBinding();

    // The main frame has a new window object: the last page's object stops answering, the player
    // unloads and the video hole goes.
    void clear();
    // Makes the new window an object of its own, which object() hands back for window.wiiu.player.
    void install(WebCore::LocalFrame&, JSGlobalContextRef);
    JSObjectRef object() const { return m_object; }

    // For the page's calls.
    Player& player() { return m_player; }
    const Player::Status& status() const { return m_status; }
    void refresh() { m_status = m_player.status(); }
    void attach(WebCore::Element&);
    void detach();

private:
    void release();
    void poll();
    void fire(const char* type);

    Player& m_player;
    // What status() said last, for the page to read.
    Player::Status m_status;
    // What the page was last told about.
    Player::Status m_reported;
    JSGlobalContextRef m_context { nullptr };
    JSObjectRef m_object { nullptr };
    WeakPtr<WebCore::LocalFrame> m_frame;
    WebCore::Timer m_timer;
    MonotonicTime m_lastTime;
    // The first caption event got its log line.
    bool m_captionLogged { false };
};

} // namespace Biscotti
