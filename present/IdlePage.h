// window.wiiu.idle for an app's pages: Biscotti::Idle over the app's IdleManager. The app gives it
// to its View with setIdle and calls poll on the engine thread every pass, which tells the page
// when the screensaver comes or goes. With no manager (IDLE=0) the page reads "active" for good.
//
// Provisional.

#pragma once

#include "Biscotti.h"
#include "Idle.h"

namespace Present {

class IdlePage final : public Biscotti::Idle {
public:
    explicit IdlePage(IdleManager* manager)
        : m_manager(manager)
    {
        if (m_manager)
            m_seen = m_manager->changes();
    }

    std::string state() override
    {
        return m_manager && m_manager->state() == IdleState::Screensaver ? "screensaver" : "active";
    }

    void keepAwake(bool on) override
    {
        if (m_manager)
            m_manager->keepAwake(on);
    }

    void setCard(const std::string& title, const std::string& artist, const std::string& album, const std::string& artUrl) override
    {
        if (m_manager)
            m_manager->setCard({ title, artist, album, artUrl });
    }

    void poll(Biscotti::View& view)
    {
        if (!m_manager)
            return;
        uint32_t changes = m_manager->changes();
        if (changes == m_seen)
            return;
        m_seen = changes;
        view.idleChanged();
    }

private:
    IdleManager* m_manager;
    uint32_t m_seen { 0 };
};

} // namespace Present
