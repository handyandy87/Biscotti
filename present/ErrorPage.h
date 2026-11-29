// The page an app shows when its own page doesn't load, and the state that goes with it. One layout
// for every app, in the app's colors: what failed, why, a Try again link and a Leave button. A
// touch or a Wii Remote pointer presses them like any link; A retries from the
// buttons, which the app does when active() is true. B does nothing there: HOME or the Leave button leaves.
//
// Try again is a link to the address that failed, so a click is an ordinary load. The error page's
// own load can report loadStarted, so a start is only a retry once the page has settled.
//
// Provisional.

#pragma once

#include <string>

namespace Present {

struct ErrorPageOptions {
    // The app's name, the address that failed and why, plain text. Escaped here.
    std::string app;
    std::string address;
    std::string reason;
    // Under the reason, empty for none.
    std::string hint;
    // First line, empty for "<app> couldn't start."
    std::string headline;
    // CSS colors.
    std::string background { "#101010" };
    std::string text { "#eeeeee" };
    std::string dim { "#aaaaaa" };
    std::string accent { "#3a7bd5" };
    // Whether the app has a way out to offer, its exit.
    bool leave { true };
    // Mutes the page's UI sounds while it is up, for an app whose sounds are held by default.
    bool muteSounds { false };
    // The network link is down: the headline and hint say so in place of the ones above, and the
    // address is left out.
    bool noNetwork { false };
};

inline std::string errorPageEscape(const std::string& text)
{
    std::string out;
    for (char character : text) {
        switch (character) {
        case '&':
            out += "&amp;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        case '"':
            out += "&quot;";
            break;
        default:
            out += character;
        }
    }
    return out;
}

inline std::string errorPageHTML(const ErrorPageOptions& options)
{
    std::string headline = options.noNetwork ? "No network connection."
        : options.headline.empty()           ? options.app + " couldn't start."
                                             : options.headline;
    std::string hint = options.noNetwork
        ? "The console isn't connected to the internet, and it's trying again. Check the connection in System Settings."
        : options.hint;
    std::string page = "<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\"><title>" + errorPageEscape(options.app)
        + "</title><style>"
          "body{margin:0;height:100vh;display:flex;flex-direction:column;align-items:center;justify-content:center;"
          "background:" + options.background + ";color:" + options.text + ";font:32px sans-serif;text-align:center}"
          "h1{margin:0 0 28px;font-size:48px}p{margin:10px 120px;color:" + options.dim + ";word-break:break-all}"
          ".row{display:flex;gap:32px;margin-top:40px}"
          ".b{display:block;min-width:300px;padding:22px 40px;border-radius:12px;font:inherit;border:0;"
          "background:" + options.accent + ";color:" + options.text + ";text-decoration:none}"
          "</style></head><body><h1>" + errorPageEscape(headline) + "</h1>";
    if (!options.address.empty() && !options.noNetwork)
        page += "<p>" + errorPageEscape(options.address) + "</p>";
    if (!options.reason.empty())
        page += "<p>" + errorPageEscape(options.reason) + "</p>";
    if (!hint.empty())
        page += "<p>" + errorPageEscape(hint) + "</p>";
    page += "<div class=\"row\"><a class=\"b\" id=\"retry\" href=\"\">Try again (A)</a>";
    if (options.leave)
        page += "<button class=\"b\" id=\"leave\" onclick=\"if(window.wiiu&&window.wiiu.exit)window.wiiu.exit()\">Leave</button>";
    page += "</div>";
    if (options.muteSounds)
        page += "<script>if(window.wiiu&&window.wiiu.sound)window.wiiu.sound.mute(true)</script>";
    page += "</body></html>";
    return page;
}

// Whether an error page is up, and whether a load that starts is a retry from the page.
class ErrorState {
public:
    // How many loops after an error page is shown that a loadStarted is its own.
    static constexpr int kSettleLoops = 2;

    // Call before the app loads the error page.
    void show()
    {
        m_active = true;
        m_settle = kSettleLoops;
    }

    // Once a loop.
    void frame()
    {
        if (m_settle > 0)
            --m_settle;
    }

    bool active() const { return m_active; }

    // The app's own retry, A or a start it loads itself.
    void retry() { m_active = false; }

    // The view's loadStarted. True when it's a retry from the page's link.
    bool loadStarted()
    {
        if (!m_active || m_settle > 0)
            return false;
        m_active = false;
        return true;
    }

private:
    bool m_active { false };
    int m_settle { 0 };
};

} // namespace Present
