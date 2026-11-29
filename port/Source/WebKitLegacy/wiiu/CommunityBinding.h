/*
 * window.wiiu.community: a View's Community service as its page sees it.
 */

#pragma once

#include "Bridge.h"
#include "Community.h"
#include <JavaScriptCore/JSBase.h>
#include <WebCore/Timer.h>
#include <string>

namespace Biscotti {

class CommunityBinding {
public:
    explicit CommunityBinding(const Community::Config&);
    ~CommunityBinding();

    // The main frame has a new window object: the last page's Promises stop being answered. A post
    // that's still open in the post screen finishes, and its answer is dropped.
    void clear();
    // Puts window.wiiu.community on the new window, which has window.wiiu already, and has the
    // service look for the revival. Returns an empty string, or what went wrong.
    std::string install(JSGlobalContextRef);

private:
    void release();
    void poll();
    void tellPending();
    void tell(bool pending);

    Community::Service m_service;
    // The page's info(), post() and open(), which point at m_service.
    BridgeCalls m_calls;
    JSGlobalContextRef m_context { nullptr };
    JSObjectRef m_notify { nullptr };
    // Runs while the service has a thread or an answer waiting, and stops after that.
    WebCore::Timer m_timer;
    // The last pending the page heard, and a call taken since the last poll.
    bool m_told { false };
    bool m_raised { false };
};

} // namespace Biscotti
