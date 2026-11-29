// Mac checks for the shared error page: what it says, that the text is escaped, and when a load
// that starts counts as a retry from the page.
//   error-page-test

#include "ErrorPage.h"

#include <cstdio>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

bool has(const std::string& page, const char* part)
{
    return page.find(part) != std::string::npos;
}

} // namespace

int main()
{
    Present::ErrorPageOptions options;
    options.app = "LitefinU";
    options.address = "http://192.168.1.5:8096/<web>";
    options.reason = "Couldn't connect & \"timed out\"";
    options.hint = "Check the network.";
    options.background = "#112233";
    std::string page = Present::errorPageHTML(options);
    check(has(page, "<h1>LitefinU couldn't start.</h1>"), "default headline names the app");
    check(has(page, "&lt;web&gt;"), "the address is escaped");
    check(has(page, "&amp; &quot;timed out&quot;"), "the reason is escaped");
    check(!has(page, "<web>"), "no raw tag from the address");
    check(has(page, "Check the network."), "the hint shows");
    check(has(page, "background:#112233"), "the app's color is used");
    check(has(page, "id=\"retry\" href=\"\""), "retry is a link to the page's own address");
    check(has(page, "window.wiiu.exit()"), "leave calls the page's exit");
    check(has(page, "Try again (A)") && has(page, ">Leave</button>") && !has(page, "Leave (B)"), "only Try again names a key");

    options.headline = "Twitch couldn't load.";
    options.hint.clear();
    options.address.clear();
    page = Present::errorPageHTML(options);
    check(has(page, "<h1>Twitch couldn't load.</h1>"), "a headline replaces the default");
    check(!has(page, "<p></p>"), "empty lines are left out");

    check(!has(page, "sound.mute"), "the page leaves the sounds alone by default");
    options.muteSounds = true;
    check(has(Present::errorPageHTML(options), "wiiu.sound.mute(true)"), "muteSounds holds the sounds");
    options.muteSounds = false;

    options.leave = false;
    page = Present::errorPageHTML(options);
    check(!has(page, ">Leave</button>") && has(page, "Try again (A)"), "an app with no exit gets no Leave button");

    options.address = "http://192.168.1.5:8096/";
    options.hint = "Check the network.";
    options.noNetwork = true;
    page = Present::errorPageHTML(options);
    check(has(page, "<h1>No network connection.</h1>"), "a down link says so in the headline");
    check(has(page, "Check the connection in System Settings."), "a down link's hint replaces the app's");
    check(!has(page, "192.168.1.5") && !has(page, "Check the network."), "no address or app hint with the link down");

    Present::ErrorState state;
    check(!state.active() && !state.loadStarted(), "nothing is a retry with no error page");
    state.show();
    check(state.active(), "shown is active");
    check(!state.loadStarted() && state.active(), "the error page's own start is not a retry");
    state.frame();
    check(!state.loadStarted(), "still settling after one loop");
    state.frame();
    check(state.loadStarted() && !state.active(), "a start after it settles is a retry");
    check(!state.loadStarted(), "one retry counts once");
    state.show();
    state.retry();
    check(!state.active(), "A's retry clears it");
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
