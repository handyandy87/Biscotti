// The players an app gives a page's <video> and <audio> elements, each an ElementRouter over a Router
// of its own, and the screen's video source, which shows whichever of them has the screen. The app
// hands factory() to Biscotti::setElementPlayers and videoSource() to the screen.
//
// Make it after the engine is up and before the first page, and end it after the last tab, before
// the engine goes. It takes HardwareH264's foreground listener, so an app has this or a PagePlayer,
// not both.
//
// Provisional.

#pragma once

#include "ElementPlayer.h"
#include "PagePlayer.h"

#include <memory>

namespace Media {

class ElementHub;

class ElementPlayers {
public:
    explicit ElementPlayers(PagePlayer::Options);
    ~ElementPlayers();

    ElementPlayers(const ElementPlayers&) = delete;
    ElementPlayers& operator=(const ElementPlayers&) = delete;

    ElementPlayer::Factory factory();
    // The playbackRates its players play, for Biscotti::setElementPlayers. Both 0 with
    // PLAYER_RATE=0, which plays every rate at 1.
    double slowestRate() const;
    double fastestRate() const;
    Present::VideoSource& videoSource();

private:
    PagePlayer::Options m_options;
    std::unique_ptr<ElementHub> m_hub;
    bool m_rateOn { true };
};

} // namespace Media
