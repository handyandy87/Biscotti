#include "ElementPlayers.h"

#include "ElementRouter.h"
#include "HardwareH264.h"
#include "PlaybackRate.h"
#include "Router.h"

#include <cstdlib>
#include <cstring>

namespace Media {

ElementPlayers::ElementPlayers(PagePlayer::Options options)
    : m_options(std::move(options))
    , m_hub(std::make_unique<ElementHub>())
{
    // StreamPlayer's dump is for playertest, which replays one player's.
    m_options.dumpPath.clear();
    if (const char* value = getenv("PLAYER_RATE"))
        m_rateOn = strcmp(value, "0") != 0;
    ElementHub* hub = m_hub.get();
    HardwareH264::shared().setForegroundListener(this, [hub](bool foreground) {
        if (foreground)
            hub->foregroundAcquired();
        else
            hub->foregroundReleased();
    });
}

ElementPlayers::~ElementPlayers()
{
    HardwareH264::shared().setForegroundListener(this, nullptr);
}

ElementPlayer::Factory ElementPlayers::factory()
{
    return [this](bool video) -> std::unique_ptr<ElementPlayer> {
        return std::make_unique<ElementRouter>(makeRouter(m_options, !video), video, *m_hub, m_options.log);
    };
}

double ElementPlayers::slowestRate() const
{
    return m_rateOn ? kSlowestRate : 0;
}

double ElementPlayers::fastestRate() const
{
    return m_rateOn ? kFastestRate : 0;
}

Present::VideoSource& ElementPlayers::videoSource()
{
    return *m_hub;
}

} // namespace Media
