// window.wiiu: its version, capabilities and has() on a page from an origin the app names, with and
// without the player, and no window.wiiu on a page from anywhere else. The version and the
// capability list go into the results as the page read them.

#include "browsertest.h"
#include "driver.h"
#include "BridgeCapabilities.h"
#include "BiscottiInternal.h"

#include <cstdio>
#include <map>
#include <sstream>
#include <string>

namespace browsertest {

namespace {

// A player that plays nothing and says it only does live, with a pick of the variants.
class LivePlayer final : public Biscotti::Player {
public:
    void load(const std::string&, double) override { }
    void unload() override { }
    void play() override { }
    void pause() override { }
    void seek(double) override { }
    bool setQuality(int) override { return true; }
    void setVolume(double) override { }
    void setMuted(bool) override { }
    Status status() override { return { }; }
    Features features() override { return { true, false, false, true, true }; }
};

// The page's "bridge has" line as name to true or false.
std::map<std::string, bool> hasLine(const std::string& rest)
{
    std::map<std::string, bool> answers;
    std::istringstream words(rest);
    std::string word;
    while (words >> word) {
        auto equals = word.find('=');
        if (equals != std::string::npos)
            answers[word.substr(0, equals)] = word.substr(equals + 1) == "true";
    }
    return answers;
}

// Loads bridge.html and checks what every page with window.wiiu has. Hands back its has() answers.
std::map<std::string, bool> loadBridgePage(Driver& driver, const char* which)
{
    std::string label(which);
    size_t mark = driver.mark();
    driver.load(testURL("bridge.html"));
    std::string rest;
    if (!driver.logged(mark, "bridge version ", rest)) {
        std::string origin;
        driver.logged(mark, "bridge none ", origin, 0);
        expect(false, label + ": the page has window.wiiu.version", origin.empty() ? "the page didn't say" : "none for " + origin);
        return { };
    }
    expect(true, label + ": the page has window.wiiu.version");
    expect(rest == Biscotti::bridgeVersionString(), label + ": this build's version", rest);
    std::ostringstream parts;
    parts << Biscotti::kBridgeMajor << ' ' << Biscotti::kBridgeMinor << ' ' << Biscotti::kBridgePatch;
    expect(driver.logged(mark, "bridge parts ", rest) && rest == parts.str(), label + ": major, minor and patch as numbers", rest);
    expect(driver.logged(mark, "bridge capabilities ", rest) && rest.size() > 2, label + ": capabilities", rest);
    expect(driver.logged(mark, "bridge fixed ", rest) && rest == "true", label + ": frozen and read-only", rest);
    if (!expect(driver.logged(mark, "bridge has ", rest), label + ": has() answers", rest))
        return { };
    auto answers = hasLine(rest);
    expect(answers.count("nothing.here") && !answers["nothing.here"], label + ": has() is false for a name it doesn't know");
    expect(answers["storage"] && answers["storage.cookies"] && answers["storage.localStorage"], label + ": cookies and localStorage");
    expect(answers["storage.persistent"] == Biscotti::cookiesKeptOnDisk(), label + ": storage.persistent says where the cookie jar is",
        Biscotti::cookiesKeptOnDisk() ? "on disk" : "in memory");
    return answers;
}

void bridge()
{
    beginTest("bridge");

    // An app that brings up a keyboard and hands the page the GamePad's touches and buttons.
    {
        Driver driver;
        auto client = driver.client();
        client.textFieldFocused = [](const Biscotti::TextField&) { };
        Biscotti::View view(viewWidth(), viewHeight(), std::move(client));
        driver.attach(view);
        view.setBridgeOrigins({ "file://" });
        view.setInput({ true, true });
        view.setDiscovery({ 7359 });
        auto answers = loadBridgePage(driver, "no player");
        expect(!answers["player"], "no player: has(\"player\") is false");
        expect(answers["keyboard"], "no player: the keyboard");
        expect(answers["gamepad"] && answers["gamepad.touch"] && answers["gamepad.buttons"], "no player: the GamePad's touches and buttons");
        std::string rest;
        expect(driver.logged(0, "bridge player ", rest) && rest == "none", "no player: no window.wiiu.player", rest);

        expect(answers["discovery"] && answers["discovery.ports"], "discovery: has(\"discovery\") with the app's port");
        expect(driver.logged(0, "bridge discovery ", rest) && rest == "all there", "discovery: every window.wiiu.discovery member is there", rest);
        expect(driver.logged(0, "bridge discovery refused ", rest) && rest == "true", "discovery: a port the app didn't allow is refused", rest);
        expect(driver.logged(0, "bridge discovery started ", rest) && rest == "true true", "discovery: a Jellyfin probe starts", rest);
        // Done when a Jellyfin server is on the LAN, a timeout error when there's none. Either one
        // is the event reaching the page.
        bool done = driver.logged(0, "bridge discovery event done ", rest, 3);
        bool failed = !done && driver.logged(0, "bridge discovery event error ", rest, 0.5);
        expect(done || failed, "discovery: the run ends with done or error", rest);
        if (driver.logged(0, "bridge discovery event answer ", rest, 0))
            expect(rest.rfind("{\"address\":", 0) == 0, "discovery: an answer has address, port and data", rest);
        driver.detach();
    }

    // The player on the same page, and a View that says nothing about a keyboard or the GamePad.
    {
        LivePlayer player;
        TestView test;
        test.view.setPlayer(&player, { "file://" });
        auto answers = loadBridgePage(test.driver, "live player");
        expect(answers["player"] && answers["player.live"] && answers["player.quality"], "live player: has live and a pick of the variants");
        expect(answers["player.ads"], "live player: follows stitched ads");
        expect(!answers["player.vod"] && !answers["player.seek"], "live player: no on-demand and no seek");
        expect(!answers["keyboard"] && !answers["gamepad"], "live player: no keyboard or GamePad when the app doesn't say");
        expect(!answers["discovery"], "live player: no discovery when the app allows no ports");
        std::string rest;
        expect(test.driver.logged(0, "bridge player ", rest) && rest == "all there", "live player: every window.wiiu.player member is there", rest);

        expect(answers["storage.persistent"], "live player: storage kept in the data folder", dataDirectory());

        // A page from an origin the app didn't name.
        size_t mark = test.driver.mark();
        test.view.loadHTML("<script>console.log(window.wiiu ? 'bridge there' : 'bridge none')</script>", "https://elsewhere.invalid/");
        expect(test.driver.logged(mark, "bridge ", rest) && rest == "none", "another origin gets no window.wiiu", rest);
        test.view.setPlayer(nullptr, { });
    }

    // The cookie jar falling back to memory, opened under a file where it can't be, then back in
    // the data folder. A path under a file that isn't there reads as no jar yet, which opens fine, so
    // the file is made first: the jar's own doesn't exist before its first save.
    {
        TestView test;
        test.view.setBridgeOrigins({ "file://" });
        if (!expect(Biscotti::cookiesKeptOnDisk(), "the data folder's cookie jar is on disk"))
            return;
        const std::string notAFolder = dataDirectory() + "/cookie-fallback-file";
        if (FILE* file = fopen(notAFolder.c_str(), "w")) {
            fputs("a file where the jar's folder would be", file);
            fclose(file);
        }
        Biscotti::reopenCookieJar(notAFolder + "/under-a-file.db");
        expect(!Biscotti::cookiesKeptOnDisk(), "a cookie jar that can't be opened falls back to memory");
        auto answers = loadBridgePage(test.driver, "cookies in memory");
        expect(!answers["storage.persistent"], "cookies in memory: storage.persistent is false");
        Biscotti::reopenCookieJar(dataDirectory() + "/cookie.jar.db");
        remove(notAFolder.c_str());
        expect(Biscotti::cookiesKeptOnDisk(), "the data folder's cookie jar opens again");
        answers = loadBridgePage(test.driver, "cookies on disk again");
        expect(answers["storage.persistent"], "cookies on disk again: storage.persistent is true");
    }
}

CheckSet checks(850, bridge);

} // namespace

} // namespace browsertest
