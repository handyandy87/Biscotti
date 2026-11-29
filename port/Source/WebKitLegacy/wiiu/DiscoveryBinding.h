/*
 * window.wiiu.discovery: a View's Discovery service as its page sees it.
 */

#pragma once

#include "Discovery.h"
#include <JavaScriptCore/JSBase.h>
#include <WebCore/Timer.h>

namespace Biscotti {

class DiscoveryBinding {
public:
    // ports are the ones a page may probe, which the app names.
    explicit DiscoveryBinding(std::vector<uint16_t> ports);
    ~DiscoveryBinding();

    // The main frame has a new window object: the run stops and the last page's object stops
    // answering.
    void clear();
    // Makes the new window an object of its own, which object() hands back for
    // window.wiiu.discovery. The budget of starts is the service's and carries across pages.
    void install(JSGlobalContextRef);
    JSObjectRef object() const { return m_object; }
    const std::vector<uint16_t>& ports() const { return m_service.ports(); }

    // For the page's calls.
    Discovery::Service& service() { return m_service; }
    void started();
    void stopped();

private:
    void release();
    void poll();
    void fire(const char* type, JSValueRef detail);

    Discovery::Service m_service;
    JSGlobalContextRef m_context { nullptr };
    JSObjectRef m_object { nullptr };
    WebCore::Timer m_timer;
    // Goes up with each start and stop, so a poll stops handing out a run the page has left.
    unsigned m_generation { 0 };
};

} // namespace Biscotti
