// The console browser's look for pages: a style sheet under every page, a load error shown in place
// of the page, and form controls drawn from a skin file. The console's own Skin.dat and UserCss.dat
// aren't in the app; copied to sd:/wiiu/browsertest/browser/ from the browser's title, they get
// checked too.

#include "browsertest.h"
#include "driver.h"

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace browsertest {

namespace {

const std::string kOriginals = "/vol/external01/wiiu/browsertest/browser/";

std::string base64(const std::string& text)
{
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t index = 0; index < text.size(); index += 3) {
        uint32_t chunk = static_cast<uint8_t>(text[index]) << 16;
        if (index + 1 < text.size())
            chunk |= static_cast<uint8_t>(text[index + 1]) << 8;
        if (index + 2 < text.size())
            chunk |= static_cast<uint8_t>(text[index + 2]);
        out += digits[(chunk >> 18) & 63];
        out += digits[(chunk >> 12) & 63];
        out += index + 1 < text.size() ? digits[(chunk >> 6) & 63] : '=';
        out += index + 2 < text.size() ? digits[chunk & 63] : '=';
    }
    return out;
}

std::string readFile(const std::string& path)
{
    std::string text;
    if (FILE* file = fopen(path.c_str(), "rb")) {
        char buffer[4096];
        size_t read;
        while ((read = fread(buffer, 1, sizeof(buffer), file)) > 0)
            text.append(buffer, read);
        fclose(file);
    }
    return text;
}

// Loads look.html into test and waits for its script, which defines styles().
bool loadLook(TestView& test)
{
    size_t mark = test.driver.mark();
    std::string rest;
    return test.driver.load(testURL("look.html")) && test.driver.logged(mark, "look ready", rest);
}

void userStyleSheet()
{
    beginTest("usercss");
    TestView test;
    loadLook(test);
    std::string before;
    test.driver.run("styles()", "styles ", before);
    // The same kind of rules as the console's: no scroll bars, and something to see it took.
    Biscotti::setUserStyleSheet("data:text/css;charset=utf-8;base64," + base64("::-webkit-scrollbar{width:0;height:0}#link{letter-spacing:3px}"));
    std::string rest;
    expect(test.driver.run("styles()", "styles ", rest) && rest == "3px 0", "a style sheet reaches a page that's open", before + " then " + rest);
    TestView second;
    loadLook(second);
    expect(second.driver.run("styles()", "styles ", rest) && rest == "3px 0", "and a page made after", rest);
    Biscotti::setUserStyleSheet("");
    expect(test.driver.run("styles()", "styles ", rest) && rest == before, "and goes when it's taken away", rest);
}

void errorPage()
{
    beginTest("errorpage");
    TestView test;
    auto missing = testURL("look-missing.html");
    test.driver.load(missing);
    expect(test.driver.failures == 1, "a page that isn't there fails", test.driver.failure);
    test.view.loadErrorPage("<!DOCTYPE html><title>Load error</title><p>That page didn't load.</p>"
        "<script>console.log('error page ' + location.href)</script>", missing);
    std::string rest;
    expect(test.driver.logged(0, "error page ", rest) && rest == missing, "the error shows as the page that failed", rest);
    expect(waitFor([&] { return test.driver.title == "Load error"; }, 3), "with its own title", test.driver.title);
    snapshot(test.view, "error");
}

void skin()
{
    beginTest("skin");
    auto refused = Biscotti::setFormControlSkin("/vol/content/tests/look.html");
    expect(refused == "not a skin file", "a file that isn't a skin is refused", refused);

    struct stat info;
    auto path = kOriginals + "Skin.dat";
    if (stat(path.c_str(), &info)) {
        logLine("SKIP skin: no %s", path.c_str());
        return;
    }
    TestView test;
    loadLook(test);
    Box box;
    std::vector<uint32_t> before;
    test.driver.box("box", box);
    readPixels(test.view, box.x, box.y, box.width, box.height, before);
    snapshot(test.view, "adwaita");
    auto loaded = Biscotti::setFormControlSkin(path);
    expect(loaded.find(" images") != std::string::npos, "the console's skin loads", loaded);
    loadLook(test);
    std::vector<uint32_t> after;
    readPixels(test.view, box.x, box.y, box.width, box.height, after);
    size_t changed = 0;
    for (size_t index = 0; index < before.size() && index < after.size(); ++index)
        changed += before[index] != after[index];
    expect(!before.empty() && after.size() == before.size() && changed, "a check box comes out in the skin's art",
        std::to_string(changed) + " of " + std::to_string(before.size()) + " pixels changed");
    snapshot(test.view, "skinned");

    auto css = readFile(kOriginals + "UserCss.dat");
    while (!css.empty() && (css.back() == '\n' || css.back() == '\r' || css.back() == ' '))
        css.pop_back();
    if (css.compare(0, 5, "data:")) {
        logLine("SKIP skin: no UserCss.dat beside it");
    } else {
        Biscotti::setUserStyleSheet(css);
        loadLook(test);
        std::string rest;
        expect(test.driver.run("styles()", "styles ", rest) && rest.size() > 2 && !rest.compare(rest.size() - 2, 2, " 0"), "the console's style sheet hides scroll bars", rest);
        snapshot(test.view, "original");
        Biscotti::setUserStyleSheet("");
    }
    Biscotti::setFormControlSkin("");
}

CheckSet checks(500, [] {
    userStyleSheet();
    errorPage();
    skin();
});

} // namespace

} // namespace browsertest
