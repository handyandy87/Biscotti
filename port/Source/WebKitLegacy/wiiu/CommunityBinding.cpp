/*
 * window.wiiu.community over the JavaScriptCore C API. post() hands the post to the service's own
 * thread and returns; answers go out from a timer on the engine thread, never from inside a call,
 * so a page's then() never runs while it's still in post().
 */

#include "WebKit.h"
#include "CommunityBinding.h"

#include "Bridge.h"
#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSValueRef.h>
#include <coreinit/debug.h>

namespace Biscotti {

static constexpr auto pollInterval = 100_ms;

CommunityBinding::CommunityBinding(const Community::Config& config)
    : m_service(config)
    , m_timer([this] { poll(); })
{
    m_service.setLog([](const std::string& line) { OSReport("window.wiiu.%s\n", line.c_str()); });
    m_service.setOnActive([this] {
        // A call taken now: the page can read pending as true, so it hears the event for it too.
        if (m_service.pending())
            m_raised = true;
        if (!m_timer.isActive())
            m_timer.startRepeating(pollInterval);
    });
}

CommunityBinding::~CommunityBinding()
{
    release();
}

void CommunityBinding::clear()
{
    release();
}

std::string CommunityBinding::install(JSGlobalContextRef context)
{
    release();
    JSObjectRef notify = nullptr;
    auto error = installCommunity(context, &m_service, &notify, &m_calls);
    if (!error.empty())
        return error;
    m_context = JSGlobalContextRetain(context);
    m_notify = notify;
    m_told = false;
    m_raised = false;
    m_service.prepare();
    return { };
}

void CommunityBinding::release()
{
    m_calls.revoke();
    if (!m_notify)
        return;
    JSValueUnprotect(m_context, m_notify);
    JSGlobalContextRelease(m_context);
    m_notify = nullptr;
    m_context = nullptr;
}

void CommunityBinding::poll()
{
    tellPending();
    for (auto& result : m_service.takeResults()) {
        // The page that asked is gone, or a then() of an earlier answer took the object away.
        if (!m_notify)
            continue;
        auto error = notifyCommunity(m_context, m_notify, result);
        if (!error.empty())
            OSReport("window.wiiu.community answer %u threw: %s\n", static_cast<unsigned>(result.request), error.c_str());
    }
    if (!m_service.active())
        m_timer.stop();
}

// Sends the page each change of pending since the last one it heard. A call that was taken and is
// over again by this poll still sends true, then false.
void CommunityBinding::tellPending()
{
    bool now = m_service.pending();
    bool raised = m_raised;
    m_raised = false;
    if (!m_notify)
        return;
    if (raised && !m_told && !now)
        tell(true);
    if (now != m_told)
        tell(now);
}

void CommunityBinding::tell(bool pending)
{
    m_told = pending;
    // A handler of the last event took the page's object away.
    if (!m_notify)
        return;
    auto error = notifyCommunityPending(m_context, m_notify, pending);
    if (!error.empty())
        OSReport("window.wiiu.community pending event threw: %s\n", error.c_str());
}

} // namespace Biscotti
