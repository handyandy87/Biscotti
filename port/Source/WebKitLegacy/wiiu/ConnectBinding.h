/*
 * window.wiiu.connect: the app's Connect player, a Connect::Driver, as a View's page sees it.
 */

#pragma once

#include "ConnectModel.h"
#include <JavaScriptCore/JSBase.h>
#include <WebCore/Timer.h>

namespace Biscotti {

class ConnectBinding {
public:
    // The driver belongs to the app and has to outlive the binding.
    explicit ConnectBinding(Connect::Driver&);
    ~ConnectBinding();

    // The main frame has a new window object: the last page's object stops answering.
    void clear();
    // Makes the new window an object of its own, which object() hands back for
    // window.wiiu.connect.
    void install(JSGlobalContextRef);
    JSObjectRef object() const { return m_object; }

    // For the page's calls.
    Connect::Driver& driver() { return m_driver; }
    JSGlobalContextRef context() const { return m_context; }

private:
    void release();
    void poll();
    void fire(const char* type, const std::string& json);

    Connect::Driver& m_driver;
    JSGlobalContextRef m_context { nullptr };
    JSObjectRef m_object { nullptr };
    WebCore::Timer m_timer;
    // Events kept from before install for the first poll.
    std::vector<Connect::Event> m_held;
};

} // namespace Biscotti
