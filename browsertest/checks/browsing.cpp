// BiscottiBrowsing.h's Tab: history, dialogs, <select> lists, hit tests, windows, refusals, zoom,
// spatial navigation, logins, site data, visibility, languages and the script time limit, then
// closing while a page loads, certificates, authentication, cookies, form resubmission,
// Accept-Language and the disk cache over the network.

#include "browsertest.h"
#include "cacheentries.h"
#include "driver.h"

#include "BiscottiBrowsing.h"

#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <wiiucompat.h>

namespace browsertest {

namespace {

using Biscotti::Certificate;
using Biscotti::Key;
using Biscotti::Popup;
using Biscotti::PopupItem;
using Biscotti::Rect;
using Biscotti::Security;
using Biscotti::Tab;
using Biscotti::TabClient;

const char* securityName(Security security)
{
    switch (security) {
    case Security::None:
        return "none";
    case Security::Secure:
        return "secure";
    case Security::InsecureContent:
        return "insecure content";
    case Security::Unverified:
        return "unverified";
    }
    return "?";
}

Box toBox(const Rect& rect)
{
    return { rect.x, rect.y, rect.width, rect.height };
}

// A Tab with its Driver.
struct TestTab {
    explicit TestTab(TabClient&& client = { })
        : tab(viewWidth(), viewHeight(), driver.client(), std::move(client))
    {
        driver.attach(tab.view());
    }

    ~TestTab()
    {
        driver.detach();
    }

    Driver driver;
    Tab tab;
};

void history()
{
    beginTest("history");
    unsigned changes = 0;
    std::vector<double> progress;
    TabClient client;
    client.historyChanged = [&] { ++changes; };
    client.progress = [&](double value) { progress.push_back(value); };
    TestTab test(std::move(client));
    test.driver.load(testURL("history-a.html"));
    expect(test.tab.title() == "History A" && test.tab.url() == testURL("history-a.html"), "title and url", test.tab.title() + " " + test.tab.url());
    expect(!progress.empty() && progress.back() == 1, "progress ends at 1", std::to_string(progress.size()) + " updates");
    expect(test.tab.security() == Security::None, "a file isn't secure", securityName(test.tab.security()));
    expect(!test.tab.canGoBack() && !test.tab.canGoForward(), "nowhere to go at first");
    test.driver.load(testURL("history-b.html"));
    expect(test.tab.canGoBack(), "back after a second page");
    expect(changes > 0, "history changes reported", std::to_string(changes));
    test.tab.goBack();
    expect(waitFor([&] { return test.tab.url() == testURL("history-a.html"); }, 10), "back to page A", test.tab.url());
    expect(test.tab.canGoForward(), "then forward");
    test.tab.goForward();
    expect(waitFor([&] { return test.tab.url() == testURL("history-b.html"); }, 10), "forward to page B", test.tab.url());
    size_t mark = test.driver.mark();
    test.tab.reload();
    std::string rest;
    expect(test.driver.logged(mark, "history b", rest, 10), "reload runs the page again");
}

void dialogs()
{
    beginTest("dialogs");
    std::string confirmMessage;
    std::string promptMessage;
    std::string promptDefault;
    TabClient client;
    client.confirm = [&](const std::string& message) {
        confirmMessage = message;
        return true;
    };
    client.prompt = [&](const std::string& message, const std::string& defaultText, std::string& result) {
        promptMessage = message;
        promptDefault = defaultText;
        result = "Biscotti Web";
        return true;
    };
    TestTab test(std::move(client));
    test.driver.load(testURL("dialogs.html"));
    std::string rest;
    expect(test.driver.run("askConfirm()", "confirm ", rest) && rest == "true", "confirm gets the app's answer", rest);
    expect(confirmMessage == "Leave this page?", "confirm's message", confirmMessage);
    expect(test.driver.run("askPrompt()", "prompt ", rest) && rest == "Biscotti Web", "prompt gets the app's text", rest);
    expect(promptMessage == "What's this browser called?" && promptDefault == "Wii U", "prompt's message and default", promptMessage + " / " + promptDefault);
}

void popup()
{
    beginTest("popup");
    std::optional<Popup> opened;
    bool closed = false;
    TabClient client;
    client.popupOpened = [&](const Popup& popup) { opened = popup; };
    client.popupClosed = [&] { closed = true; };
    TestTab test(std::move(client));
    test.driver.load(testURL("popup.html"));
    Box list;
    if (!expect(test.driver.box("list", list), "the select is laid out"))
        return;
    test.driver.click(list.x + list.width / 2, list.y + list.height / 2);
    if (!expect(waitFor([&] { return opened.has_value(); }, 3), "a click opens the list"))
        return;
    snapshot(test.tab.view(), "open");
    auto& items = opened->items;
    expect(items.size() == 6, "six items, the group's label among them", std::to_string(items.size()));
    if (items.size() == 6) {
        expect(items[0].kind == PopupItem::Kind::Option && items[0].text == "Google", "first option", items[0].text);
        expect(items[2].kind == PopupItem::Kind::Group && items[2].text == "More", "group label", items[2].text);
        expect(!items[4].enabled && items[3].enabled, "disabled option");
    }
    expect(opened->selected == 1, "Yahoo! starts chosen", std::to_string(opened->selected));
    expect(opened->box.width >= 300 && opened->box.height > 0, "the select's box", boxText(toBox(opened->box)));
    size_t mark = test.driver.mark();
    test.tab.choosePopupItem(5);
    std::string rest;
    expect(test.driver.logged(mark, "changed ", rest) && rest == "duck", "the answer reaches the page", rest);

    // Open again, and the page takes the select away before the app answers.
    opened.reset();
    test.driver.click(list.x + list.width / 2, list.y + list.height / 2);
    expect(waitFor([&] { return opened.has_value(); }, 3), "it opens a second time");
    test.tab.view().runJavaScript("list.remove()");
    expect(waitFor([&] { return closed; }, 3), "the page closing it reaches the app");
    test.tab.choosePopupItem(0);
}

void hitTest()
{
    beginTest("hittest");
    int iconWidth = 0;
    int iconHeight = 0;
    uint32_t iconCenter = 0;
    TabClient client;
    client.iconChanged = [&](const uint32_t* pixels, int width, int height) {
        iconWidth = width;
        iconHeight = height;
        iconCenter = pixels[(height / 2) * width + width / 2];
    };
    TestTab test(std::move(client));
    test.driver.load(testURL("hittest.html"));
    Box link;
    Box image;
    Box text;
    if (!expect(test.driver.box("link", link) && test.driver.box("image", image) && test.driver.box("text", text), "the page is laid out"))
        return;
    auto hit = test.tab.hitTest(link.x + 10, link.y + link.height / 2);
    expect(hit.link == testURL("history-b.html"), "a link", hit.link);
    expect(hit.linkText == "A link to page B", "its text", hit.linkText);
    hit = test.tab.hitTest(image.x + image.width / 2, image.y + image.height / 2);
    expect(hit.image == testURL("icon.png") && hit.link.empty(), "an image", hit.image);
    hit = test.tab.hitTest(text.x + 20, text.y + text.height / 2);
    expect(hit.link.empty() && hit.image.empty() && !hit.editable && !hit.selection, "plain text");

    std::string rest;
    test.driver.run("selectText()", "selected", rest);
    auto selected = test.tab.selectedText();
    expect(!selected.compare(0, 18, "Biscotti Web stands in"), "selected text", selected);
    hit = test.tab.hitTest(text.x + 20, text.y + text.height / 2);
    expect(hit.selection, "a point over the selection");

    Rect block;
    bool found = test.tab.blockAt(text.x + 20, text.y + text.height / 2, block);
    expect(found && near(toBox(block), text), "the block under a word is its paragraph", boxText(toBox(block)) + " for " + boxText(text));

    // Selecting by touch: a word, run out to the last line and back, never a link's text.
    test.tab.clearSelection();
    expect(test.tab.selectedText().empty(), "clearSelection takes the selection off");
    bool picked = test.tab.selectAt(text.x + 20, text.y + 20, false);
    expect(picked && test.tab.selectedText() == "Biscotti Web", "selectAt picks the word", test.tab.selectedText());
    test.tab.selectAt(text.x + 5, text.y + text.height - 10, true);
    selected = test.tab.selectedText();
    expect(!selected.compare(0, 18, "Biscotti Web stands in") && selected.size() > 40, "an extend runs to the word there", selected);
    test.tab.selectAt(text.x + 20, text.y + 20, true);
    expect(test.tab.selectedText() == "Biscotti Web", "and back", test.tab.selectedText());
    expect(!test.tab.selectAt(link.x + 10, link.y + link.height / 2, false), "a link's text can't be selected");
    expect(!test.tab.selectAt(link.x + 10, link.y + link.height / 2, true), "nor run out from after that");
    test.tab.clearSelection();

    // Find: "the" is in the text twice, whatever the case, and next and previous wrap.
    expect(test.tab.findCount("THE") == 2, "findCount counts the matches ignoring case", std::to_string(test.tab.findCount("THE")));
    expect(test.tab.findCount("no such words") == 0 && !test.tab.findNext("no such words", true), "no match counts none and finds none");
    expect(test.tab.findNext("the", true) && test.tab.selectedText() == "the", "findNext selects a match", test.tab.selectedText());
    expect(test.tab.findNext("the", true) && test.tab.findNext("the", true) && test.tab.selectedText() == "the", "and wraps past the last");
    expect(test.tab.findNext("the", false) && test.tab.selectedText() == "the", "findNext backwards finds one too");
    test.tab.clearFind();
    expect(test.tab.selectedText().empty(), "clearFind takes the selection off");

    expect(waitFor([&] { return iconWidth > 0; }, 5), "the page's icon arrives");
    // A purple square with a white middle, premultiplied ARGB.
    expect(iconWidth == 16 && iconHeight == 16 && iconCenter == 0xffffffff, "decoded", std::to_string(iconWidth) + "x" + std::to_string(iconHeight));
}

void newWindow()
{
    beginTest("window");
    std::unique_ptr<TestTab> opened;
    std::string openedURL;
    TabClient client;
    client.newWindow = [&](const std::string& url) -> Tab* {
        openedURL = url;
        opened = std::make_unique<TestTab>();
        return &opened->tab;
    };
    TestTab test(std::move(client));
    test.driver.load(testURL("window.html"));
    Box link;
    if (!expect(test.driver.box("link", link), "the link is laid out"))
        return;
    test.driver.click(link.x + 10, link.y + link.height / 2);
    if (!expect(waitFor([&] { return opened != nullptr; }, 3), "a link with a target asks for a window"))
        return;
    expect(openedURL == testURL("history-b.html"), "for the link's URL", openedURL);
    expect(waitFor([&] { return opened->tab.url() == testURL("history-b.html"); }, 10), "the new Tab loads it", opened->tab.url());
    expect(test.tab.url() == testURL("window.html"), "and the first stays where it was", test.tab.url());
}

void refusals()
{
    beginTest("refusals");
    bool fileRefused = false;
    std::string download;
    TabClient client;
    client.fileChooserRefused = [&] { fileRefused = true; };
    client.downloadRefused = [&](const std::string& url) { download = url; };
    TestTab test(std::move(client));
    test.driver.load(testURL("refusals.html"));
    Box file;
    Box link;
    if (!expect(test.driver.box("file", file) && test.driver.box("download", link), "the page is laid out"))
        return;
    test.driver.click(file.x + 20, file.y + file.height / 2);
    expect(waitFor([&] { return fileRefused; }, 3), "a file input's chooser is turned down");
    test.driver.click(link.x + 10, link.y + link.height / 2);
    expect(waitFor([&] { return !download.empty(); }, 5), "a download is turned down", download);
    idle(0.5);
    expect(test.tab.url() == testURL("refusals.html"), "and the page stays", test.tab.url());
}

void zoom()
{
    beginTest("zoom");
    TestTab test;
    test.driver.load(testURL("zoom.html"));
    std::string rest;
    expect(test.driver.logged(0, "width ", rest) && rest == std::to_string(viewWidth()), "the page is as wide as the view", rest);
    test.tab.setZoom(2, 1);
    expect(test.driver.run("report()", "width ", rest) && rest == std::to_string(viewWidth() / 2), "page zoom 2 lays it out half as wide", rest);
    expect(test.tab.pageZoom() == 2 && test.tab.textZoom() == 1, "zoom reads back");
    test.tab.setZoom(1, 1.5);
    expect(test.driver.run("report()", "width ", rest) && rest == std::to_string(viewWidth()), "text zoom leaves the width", rest);
    test.tab.setZoom(1, 1);
    test.tab.setScale(2, viewWidth() / 2, viewHeight() / 2);
    expect(test.tab.scale() == 2, "scale reads back", std::to_string(test.tab.scale()));
    snapshot(test.tab.view(), "scaled");
    test.tab.setScale(1, 0, 0);
    expect(test.tab.scale() == 1, "and goes back to 1");
}

void spatialNavigation()
{
    beginTest("spatial");
    TestTab test;
    test.tab.setSpatialNavigation(true);
    test.driver.load(testURL("spatial.html"));
    Box a;
    Box b;
    Box e;
    if (!expect(test.driver.box("a", a) && test.driver.box("b", b) && test.driver.box("e", e), "the links are laid out"))
        return;
    std::string rest;
    expect(test.driver.logged(0, "focus a", rest), "A starts with focus");
    Rect focused;
    bool has = test.tab.focusedRect(focused);
    expect(has && near(toBox(focused), a), "focusedRect is A's box", boxText(toBox(focused)) + " for " + boxText(a));
    size_t mark = test.driver.mark();
    test.driver.press(Key::Right);
    expect(test.driver.logged(mark, "focus ", rest) && rest == "b", "right goes to B", rest);
    mark = test.driver.mark();
    test.driver.press(Key::Down);
    expect(test.driver.logged(mark, "focus ", rest) && rest == "e", "down goes to E", rest);
    has = test.tab.focusedRect(focused);
    expect(has && near(toBox(focused), e), "focusedRect follows", boxText(toBox(focused)) + " for " + boxText(e));
    test.tab.setSpatialNavigation(false);
    mark = test.driver.mark();
    rest.clear();
    test.driver.press(Key::Right);
    expect(!test.driver.logged(mark, "focus ", rest, 1), "with it off, right leaves focus alone", rest);
}

void logins()
{
    beginTest("login");
    bool focused = false;
    bool submitted = false;
    std::string focusedOrigin;
    std::string submittedOrigin;
    std::string savedUser;
    std::string savedPassword;
    TabClient client;
    client.loginFormFocused = [&](const std::string& origin) {
        focused = true;
        focusedOrigin = origin;
    };
    client.loginSubmitted = [&](const std::string& origin, const std::string& user, const std::string& password) {
        submitted = true;
        submittedOrigin = origin;
        savedUser = user;
        savedPassword = password;
    };
    TestTab test(std::move(client));
    test.driver.load(testURL("login.html"));
    Box user;
    Box send;
    if (!expect(test.driver.box("user", user) && test.driver.box("send", send), "the form is laid out"))
        return;
    test.driver.click(user.x + 20, user.y + user.height / 2);
    expect(waitFor([&] { return focused; }, 3), "a login field taking focus is reported");
    test.tab.fillLogin("wiiu", "cafe");
    std::string rest;
    expect(test.driver.run("reportFields()", "fields ", rest) && rest == "wiiu cafe", "fillLogin fills both fields", rest);
    test.driver.click(send.x + send.width / 2, send.y + send.height / 2);
    expect(waitFor([&] { return submitted; }, 5), "the form going off is reported");
    expect(savedUser == "wiiu" && savedPassword == "cafe", "with what it held", savedUser + " " + savedPassword);
    expect(!focusedOrigin.compare(0, 5, "file:") && focusedOrigin == submittedOrigin, "both name the form's origin", focusedOrigin + " " + submittedOrigin);
}

void siteData()
{
    beginTest("sitedata");
    TestTab test;
    test.driver.load(testURL("storage.html"));
    std::string rest;
    test.driver.run("store()", "stored now ", rest);
    expect(rest == "kept", "the page stores a value", rest);
    size_t mark = test.driver.mark();
    test.driver.load(testURL("storage.html"));
    expect(test.driver.logged(mark, "stored ", rest) && rest == "kept", "it's there on the next load", rest);
    Biscotti::deleteSiteData();
    mark = test.driver.mark();
    test.driver.load(testURL("storage.html"));
    expect(test.driver.logged(mark, "stored ", rest) && rest == "(none)", "and gone after deleteSiteData", rest);
}

unsigned cacheEntries()
{
    return countCacheEntries(dataDirectory() + "/Cache");
}

// An answer the disk cache keeps goes in, and deleteSiteData takes it out. The cache only keeps an
// answer it can check again later, one with an ETag or a Last-Modified, which httpbin.org/cache has.
// An entry's files and their removes go to the card on the SD card writer's passes, so the folder
// is looked at after a flush.
void diskCache()
{
    beginTest("diskcache");
    TestTab test;
    test.driver.load("https://httpbin.org/cache", 30);
    wiiu_writer_flush();
    expect(waitFor([] { return cacheEntries() > 0; }, 5), "an answer with an ETag goes in the disk cache", std::to_string(cacheEntries()));
    Biscotti::deleteSiteData();
    wiiu_writer_flush();
    expect(!cacheEntries(), "and deleteSiteData takes it out", std::to_string(cacheEntries()));
}

void visibility()
{
    beginTest("visibility");
    TestTab test;
    test.driver.load(testURL("visibility.html"));
    std::string rest;
    expect(test.driver.logged(0, "visibility ", rest) && rest == "visible", "a Tab starts visible", rest);
    size_t mark = test.driver.mark();
    test.tab.setVisible(false);
    expect(test.driver.logged(mark, "visibility ", rest) && rest == "hidden", "hiding it reaches the page", rest);
    mark = test.driver.mark();
    test.tab.setVisible(true);
    expect(test.driver.logged(mark, "visibility ", rest) && rest == "visible", "and showing it", rest);
}

void languageAndAgent()
{
    beginTest("language");
    std::string rest;
    {
        // None set, the engine's default.
        Biscotti::setLanguages({});
        TestTab test;
        test.driver.load(testURL("language.html"));
        expect(test.driver.logged(0, "language ", rest) && rest == "en-US en-US", "en-US with no languages set", rest);
    }
    Biscotti::setLanguages({ "fr-FR", "en" });
    TestTab test;
    test.tab.view().setUserAgent("Biscotti Web browsertest");
    test.driver.load(testURL("language.html"));
    // WebCore shows a page the first tag alone, in navigator.languages too.
    expect(test.driver.logged(0, "language ", rest) && rest == "fr-FR fr-FR", "navigator.language and navigator.languages", rest);
    expect(test.driver.run("console.log('agent ' + navigator.userAgent)", "agent ", rest) && rest == "Biscotti Web browsertest", "the user agent", rest);
    Biscotti::setLanguages({ "en-US" });
}

void longScript()
{
    beginTest("script");
    unsigned asked = 0;
    TabClient client;
    client.scriptRunningLong = [&] {
        ++asked;
        return true;
    };
    TestTab test(std::move(client));
    test.driver.load(testURL("script.html"));
    Biscotti::setScriptTimeLimit(1);
    size_t mark = test.driver.mark();
    double start = nowMs();
    test.tab.view().runJavaScript("spin()");
    double took = nowMs() - start;
    Biscotti::setScriptTimeLimit(0);
    std::string rest;
    expect(asked == 1, "a script past the limit is reported", std::to_string(asked) + " times");
    expect(took < 4000 && !test.driver.logged(mark, "spin ran out", rest, 0.2), "and stopped", std::to_string(static_cast<int>(took)) + " ms");
    expect(test.driver.run("console.log('after ' + (1 + 1))", "after ", rest) && rest == "2", "the page still runs script after", rest);
}

void certificates()
{
    beginTest("certificates");
    int rejections = 0;
    std::string rejectedHost;
    Certificate rejected;
    TabClient client;
    client.certificateRejected = [&](const std::string&, const std::string& host, const Certificate& certificate) {
        ++rejections;
        rejectedHost = host;
        rejected = certificate;
    };
    TestTab test(std::move(client));
    // curl's own account of these loads goes to the system log, for when one fails.
    setenv("WEBKIT_CURL_VERBOSE", "1", 1);
    test.driver.load("https://badssl.com/", 30);
    expect(test.tab.security() == Security::Secure, "badssl.com is secure", securityName(test.tab.security()));
    Certificate certificate;
    bool has = test.tab.certificate(certificate);
    expect(has && certificate.subject.find("badssl.com") != std::string::npos && !certificate.issuer.empty(), "its certificate",
        certificate.subject + " from " + certificate.issuer + " under " + certificate.root);
    expect(certificate.notBefore > 1500000000 && certificate.notAfter > certificate.notBefore && !certificate.error, "dates, and it checked out");

    test.driver.load("https://expired.badssl.com/", 30);
    expect(rejections == 1 && rejectedHost == "expired.badssl.com", "an expired certificate is turned down", rejectedHost);
    expect(rejected.error && rejected.errorText.find("expired") != std::string::npos, "OpenSSL's reason is the expiry", rejected.errorText);
    test.tab.allowCertificate("expired.badssl.com");
    unsigned failures = test.driver.failures;
    test.driver.load("https://expired.badssl.com/", 30);
    expect(test.driver.failures == failures && test.tab.url() == "https://expired.badssl.com/", "let through, it loads", test.tab.url());
    expect(test.tab.security() == Security::Unverified, "and shows as unverified", securityName(test.tab.security()));

    // The engine neither shows nor runs what comes over plain HTTP on an HTTPS page, so the http image
    // stays out and the page stays secure.
    test.driver.load("https://mixed.badssl.com/", 30);
    expect(test.tab.url() == "https://mixed.badssl.com/" && test.tab.security() == Security::Secure, "an http image on an https page is kept out",
        test.tab.url() + ", " + securityName(test.tab.security()));
    unsetenv("WEBKIT_CURL_VERBOSE");
}

// The page's icon over HTTPS, the way most pages have one.
void networkIcon()
{
    beginTest("networkicon");
    int iconWidth = 0;
    int iconHeight = 0;
    TabClient client;
    client.iconChanged = [&](const uint32_t*, int width, int height) {
        iconWidth = width;
        iconHeight = height;
    };
    TestTab test(std::move(client));
    test.driver.load("https://badssl.com/", 30);
    expect(waitFor([&] { return iconWidth > 0; }, 10), "badssl.com's icon arrives", std::to_string(iconWidth) + "x" + std::to_string(iconHeight));
}

void authentication()
{
    beginTest("authentication");
    bool asked = false;
    std::string host;
    std::string realm;
    TabClient client;
    client.authenticationRequested = [&](const std::string& askingHost, const std::string& askingRealm, bool) {
        asked = true;
        host = askingHost;
        realm = askingRealm;
    };
    TestTab test(std::move(client));
    unsigned loads = test.driver.loads;
    test.tab.view().load("https://httpbin.org/basic-auth/wiiu/cafe");
    if (!expect(waitFor([&] { return asked; }, 30), "a server that wants a password is reported"))
        return;
    expect(host == "httpbin.org", "with its host and realm", host + " \"" + realm + "\"");
    test.tab.authenticate("wiiu", "cafe");
    expect(waitFor([&] { return test.driver.loads > loads; }, 30), "the answer loads the page");
    auto text = test.driver.text();
    expect(text.find("\"authenticated\": true") != std::string::npos, "signed in", text.substr(0, 80));
}

void cookies()
{
    beginTest("cookies");
    TestTab test;
    test.driver.load("https://httpbin.org/cookies/set?biscottiweb=kept", 30);
    auto text = test.driver.text();
    expect(text.find("kept") != std::string::npos, "a site's cookie is kept", text.substr(0, 80));
    Biscotti::deleteCookies();
    test.driver.load("https://httpbin.org/cookies", 30);
    text = test.driver.text();
    expect(text.find("kept") == std::string::npos && text.find("cookies") != std::string::npos, "and gone after deleteCookies", text.substr(0, 80));
}

void formResubmission()
{
    beginTest("resubmission");
    unsigned asked = 0;
    TabClient client;
    client.formResubmissionRequested = [&] { ++asked; };
    TestTab test(std::move(client));
    test.tab.view().loadHTML("<form id=form method=post action='https://httpbin.org/post'><input name=biscottiweb value=posted></form>"
        "<script>document.getElementById('form').submit()</script>", "https://httpbin.org/");
    expect(waitFor([&] { return test.tab.url() == "https://httpbin.org/post" && test.driver.loads > 1; }, 30), "a form posts", test.tab.url());
    unsigned loads = test.driver.loads;
    test.tab.reload();
    expect(waitFor([&] { return asked == 1; }, 5), "reloading it asks first");
    test.tab.resubmitForm(false);
    idle(2);
    expect(test.driver.loads == loads, "answering no sends nothing");
    test.tab.reload();
    expect(waitFor([&] { return asked == 2; }, 5), "asks again");
    test.tab.resubmitForm(true);
    expect(waitFor([&] { return test.driver.loads > loads; }, 30), "yes posts again");
    auto text = test.driver.text();
    expect(text.find("posted") != std::string::npos, "with the form's data", text.substr(0, 80));
}

void acceptLanguage()
{
    beginTest("acceptlanguage");
    {
        Biscotti::setLanguages({});
        TestTab test;
        test.driver.load("https://httpbin.org/headers", 30);
        auto text = test.driver.text();
        expect(text.find("\"en-US\"") != std::string::npos, "Accept-Language is en-US with no languages set", text.substr(0, 160));
    }
    Biscotti::setLanguages({ "fr-FR", "en" });
    TestTab test;
    test.driver.load("https://httpbin.org/headers", 30);
    auto text = test.driver.text();
    expect(text.find("fr-FR") != std::string::npos, "Accept-Language carries the languages", text.substr(0, 160));
    Biscotti::setLanguages({ "en-US" });
}

// A Tab that closes while its page loads says nothing to the app on the way out. An app that holds it
// in a unique_ptr has no Tab to answer with by then. The page's request fails as it stops, and its
// handler points a form at http, which the engine reports too.
void closeWhileLoading()
{
    beginTest("close while loading");
    Driver driver;
    unsigned late = 0;
    std::unique_ptr<Tab> tab;
    TabClient client;
    client.progress = [&](double) { late += !tab; };
    Biscotti::ViewClient view = driver.client();
    view.loadFinished = [&] { late += !tab; };
    view.loadFailed = [&](const std::string&, const std::string&) { late += !tab; };
    tab = std::make_unique<Tab>(viewWidth(), viewHeight(), std::move(view), std::move(client));
    driver.attach(tab->view());
    tab->view().loadHTML("<title>Closing</title><img src='https://httpbin.org/delay/9'><form></form>"
        "<script>var x = new XMLHttpRequest; x.open('GET', 'https://httpbin.org/delay/9');"
        "x.onerror = x.onabort = function () { document.forms[0].action = 'http://httpbin.org/post'; }; x.send();</script>", "https://httpbin.org/");
    expect(waitFor([&] { return driver.title == "Closing"; }, 10), "the page is up and still loading");
    idle(0.5);
    driver.detach();
    tab.reset();
    idle(0.5);
    expect(!late, "nothing calls the app once the Tab goes", std::to_string(late) + " calls");
}

// The last of the network checks, since httpbin.org gets no cookies from here on.
void withheldCookies()
{
    beginTest("withheld cookies");
    TestTab test;
    test.driver.load("https://httpbin.org/cookies/set?biscottiweb=withheld", 30);
    auto text = test.driver.text();
    expect(text.find("withheld") != std::string::npos, "the site's cookie is sent", text.substr(0, 80));
    Biscotti::mapHost("httpbin.org", "httpbin.org", false);
    test.driver.load("https://httpbin.org/cookies", 30);
    text = test.driver.text();
    expect(text.find("withheld") == std::string::npos && text.find("cookies") != std::string::npos,
        "and not once the host is mapped without cookies", text.substr(0, 80));
    Biscotti::deleteCookies();
}

void localChecks()
{
    history();
    dialogs();
    popup();
    hitTest();
    newWindow();
    refusals();
    zoom();
    spatialNavigation();
    logins();
    siteData();
    visibility();
    languageAndAgent();
    longScript();
}

void networkChecks()
{
    networkIcon();
    closeWhileLoading();
    certificates();
    authentication();
    cookies();
    formResubmission();
    acceptLanguage();
    diskCache();
    withheldCookies();
}

CheckSet local(100, localChecks);
CheckSet network(1000, networkChecks);

} // namespace

} // namespace browsertest
