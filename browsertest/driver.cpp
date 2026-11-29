#include "driver.h"

#include "browsertest.h"

#include <cstdio>
#include <cstdlib>

namespace browsertest {

using Biscotti::Key;
using Biscotti::Pointer;

std::string boxText(const Box& box)
{
    return std::to_string(box.x) + "," + std::to_string(box.y) + " " + std::to_string(box.width) + "x" + std::to_string(box.height);
}

bool near(const Box& a, const Box& b)
{
    return std::abs(a.x - b.x) <= 2 && std::abs(a.y - b.y) <= 2 && std::abs(a.width - b.width) <= 2 && std::abs(a.height - b.height) <= 2;
}

Biscotti::ViewClient Driver::client()
{
    Biscotti::ViewClient client;
    client.titleChanged = [this](const std::string& newTitle) { title = newTitle; };
    client.urlChanged = [this](const std::string& newURL) { url = newURL; };
    client.loadStarted = [this] { ++starts; };
    client.loadFinished = [this] { ++loads; };
    client.loadFailed = [this](const std::string& failedURL, const std::string& error) {
        if (m_stopping) {
            logLine("  stopped: %s %s", failedURL.c_str(), error.c_str());
            return;
        }
        ++failures;
        failure = failedURL + " " + error;
        logLine("  load failed: %s", failure.c_str());
    };
    client.consoleMessage = [this](const std::string&, unsigned, const std::string& message) {
        console.push_back(message);
        logLine("  console: %s", message.c_str());
    };
    return client;
}

void Driver::attach(Biscotti::View& view)
{
    m_view = &view;
    watch(view);
}

void Driver::detach()
{
    if (m_view)
        unwatch(*m_view);
    m_view = nullptr;
}

bool Driver::load(const std::string& target, double seconds)
{
    // Stopping the page before reports a failure for it. It has to arrive before this load starts,
    // or it passes for this load's.
    m_stopping = true;
    m_view->runJavaScript("window.stop()");
    idle(0.05);
    m_stopping = false;
    unsigned before = loads + failures;
    m_view->load(target);
    return waitFor([&] { return loads + failures > before; }, seconds);
}

bool Driver::run(const std::string& script, const std::string& prefix, std::string& rest, double seconds)
{
    size_t from = mark();
    m_view->runJavaScript(script);
    return logged(from, prefix, rest, seconds);
}

bool Driver::logged(size_t from, const std::string& prefix, std::string& rest, double seconds)
{
    return waitFor([&] {
        for (size_t index = from; index < console.size(); ++index) {
            if (!console[index].compare(0, prefix.size(), prefix)) {
                rest = console[index].substr(prefix.size());
                return true;
            }
        }
        return false;
    }, seconds);
}

bool Driver::box(const std::string& name, Box& box)
{
    std::string rest;
    return logged(0, "rect " + name + " ", rest) && sscanf(rest.c_str(), "%d %d %d %d", &box.x, &box.y, &box.width, &box.height) == 4;
}

void Driver::click(int x, int y)
{
    m_view->pointer(Pointer::Move, x, y);
    m_view->pointer(Pointer::Down, x, y);
    m_view->pointer(Pointer::Up, x, y);
    idle(0.1);
}

void Driver::press(Key key)
{
    m_view->key(key, true);
    m_view->key(key, false);
    idle(0.1);
}

std::string Driver::text()
{
    std::string rest;
    run("console.log('text ' + document.body.innerText.replace(/\\s+/g, ' '))", "text ", rest);
    return rest;
}

TestView::TestView()
    : view(viewWidth(), viewHeight(), driver.client())
{
    driver.attach(view);
}

TestView::~TestView()
{
    driver.detach();
}

} // namespace browsertest
