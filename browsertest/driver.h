// Drives one View for the checks: what its callbacks reported, loading, script, clicks and keys.
// Test pages report back through the console, and where an element sits with a
// "rect <name> x y width height" line from tests/common.js.

#pragma once

#include "Biscotti.h"

#include <string>
#include <vector>

namespace browsertest {

struct Box {
    int x { 0 };
    int y { 0 };
    int width { 0 };
    int height { 0 };
};

std::string boxText(const Box&);
// Within 2 pixels on every side.
bool near(const Box&, const Box&);

class Driver {
public:
    Driver() = default;

    Driver(const Driver&) = delete;
    Driver& operator=(const Driver&) = delete;

    // The client to make the View with. It reports into this Driver, which has to outlive the View.
    Biscotti::ViewClient client();
    // The View to drive, which waitFor paints from now until detach(), before the View goes.
    void attach(Biscotti::View&);
    void detach();

    // Stops what the page before still has loading, then loads url and waits for the load to
    // finish or fail.
    bool load(const std::string& url, double seconds = 15);
    // Runs script and waits for a console line starting with prefix that the page logs from then
    // on, handing back the rest of the line.
    bool run(const std::string& script, const std::string& prefix, std::string& rest, double seconds = 5);
    // Waits for a console line starting with prefix from the mark'th line on.
    bool logged(size_t mark, const std::string& prefix, std::string& rest, double seconds = 5);
    size_t mark() const { return console.size(); }
    // Where the page said name is, from its rect line.
    bool box(const std::string& name, Box&);
    void click(int x, int y);
    void press(Biscotti::Key);
    // The page's text with its whitespace squeezed, for pages that aren't browsertest's own.
    std::string text();

    std::vector<std::string> console;
    unsigned starts { 0 };
    unsigned loads { 0 };
    unsigned failures { 0 };
    std::string failure;
    std::string title;
    std::string url;

private:
    Biscotti::View* m_view { nullptr };
    // While load() stops the page before, whose failures aren't a load's.
    bool m_stopping { false };
};

// A plain View with its Driver.
struct TestView {
    TestView();
    ~TestView();

    Driver driver;
    Biscotti::View view;
};

} // namespace browsertest
