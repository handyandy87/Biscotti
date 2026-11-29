// Which local pages get universal access, on the Mac: LocalAccess.h, that the frame loader client
// asks it, and WebCore's grant in Document.cpp with the setting WebPage.cpp leaves.
// usage: local-access-test [WebFrameLoaderClient.cpp [WebPage.cpp [Document.cpp|- [Biscotti.cpp]]]]

#include "LocalAccess.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

static unsigned failures;

static std::string readFile(const char* path)
{
    std::ifstream file(path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

// Document.cpp's grant for a local document: the setting, or else the client's policy, which is
// WebFrameLoaderClient::shouldForceUniversalAccessFromLocalURL.
static bool universalAccess(bool settingOn, const std::string& url)
{
    const std::string scheme = "file://";
    bool policy = !url.compare(0, scheme.size(), scheme) && LocalAccess::trusted(url.substr(scheme.size()));
    return settingOn || policy;
}

static void expect(bool condition, const std::string& what)
{
    if (!condition) {
        printf("FAIL %s\n", what.c_str());
        ++failures;
    }
}

int main(int argc, char** argv)
{
    using LocalAccess::trusted;
    expect(trusted("/vol/content/connect/index.html"), "a packaged page");
    expect(trusted("/vol/content/tests/media/page.html"), "a packaged page a folder down");
    expect(!trusted("/vol/external01/wiiu/apps/page.html"), "a page on the SD card");
    expect(!trusted("/vol/content"), "the content folder itself");
    expect(!trusted("/vol/content/"), "the content folder with a slash");
    expect(!trusted("/vol/contentx/page.html"), "a folder that starts like the content one");
    expect(!trusted("/vol/content/../external01/page.html"), "a .. out of the content folder");
    expect(!trusted("/vol/content/./page.html"), "a . segment");
    expect(!trusted("/vol/content//page.html"), "an empty segment");
    expect(!trusted(std::string("/vol/content/a\0b", 16)), "a NUL in the path");
    expect(!trusted(""), "no path");

    expect(!LocalAccess::trust("relative/folder"), "a relative folder is refused");
    expect(!LocalAccess::trust(""), "an empty folder is refused");
    expect(LocalAccess::trust("/vol/external01/wiiu/webtest/"), "an absolute folder is taken");
    expect(trusted("/vol/external01/wiiu/webtest/index.html"), "a page in a trusted folder");
    expect(!trusted("/vol/external01/wiiu/webtest2/index.html"), "a folder that starts like a trusted one");
    expect(!trusted("/vol/external01/wiiu/other/index.html"), "a page beside a trusted folder");
    expect(LocalAccess::trust("/"), "the root is taken as a folder");
    expect(!trusted("/vol/external01/page.html"), "but trusts nothing");

    expect(LocalAccess::originCounts("file://", true, "/vol/content/connect/index.html"), "file:// counts for a packaged page");
    expect(!LocalAccess::originCounts("file://", true, "/vol/external01/wiiu/apps/page.html"), "file:// doesn't count for an SD page");
    expect(!LocalAccess::originCounts("file://", false, "/vol/content/connect/index.html"), "file:// doesn't count for a page that isn't file:");
    expect(LocalAccess::originCounts("https://example.com", false, ""), "any other origin counts as listed");

    if (argc > 1) {
        std::string source = readFile(argv[1]);
        size_t at = source.find("WebFrameLoaderClient::shouldForceUniversalAccessFromLocalURL(");
        expect(at != std::string::npos, "WebFrameLoaderClient.cpp has the policy");
        std::string body = at == std::string::npos ? std::string() : source.substr(at, source.find("\n}\n", at) - at);
        expect(body.find("LocalAccess::trusted(") != std::string::npos, "the policy asks LocalAccess");
        expect(body.find("protocolIsFile()") != std::string::npos, "the policy is for file: URLs only");
    }

    if (argc > 4) {
        std::string biscotti = readFile(argv[4]);
        size_t at = biscotti.find("void didClearMainWindowObject()");
        std::string body = at == std::string::npos ? std::string() : biscotti.substr(at, biscotti.find("\n    }\n", at) - at);
        expect(body.find("LocalAccess::originCounts(") != std::string::npos, "Biscotti.cpp asks LocalAccess before giving a page window.wiiu");
        expect(body.find("counts && player && playerOrigins.contains(origin)") != std::string::npos
                && body.find("counts && bridgeOrigins.contains(origin)") != std::string::npos,
            "both origin lists need it");
    }

    if (argc > 2) {
        // WebCore's default for the setting is on. Only WebPage.cpp turning it off leaves it off.
        std::string page = readFile(argv[2]);
        expect(!page.empty(), "WebPage.cpp reads");
        bool settingOn = page.find("settings.setAllowUniversalAccessFromFileURLs(false);") == std::string::npos
            || page.find("settings.setAllowUniversalAccessFromFileURLs(true)") != std::string::npos;
        expect(universalAccess(settingOn, "file:///vol/content/connect/index.html"), "a packaged page reads any origin");
        expect(universalAccess(settingOn, "file:///vol/external01/wiiu/webtest/index.html"), "a page in a trusted folder reads any origin");
        expect(!universalAccess(settingOn, "file:///vol/external01/wiiu/apps/page.html"), "a page on the SD card keeps the file: origin's limits");
        expect(!universalAccess(settingOn, "file:///vol/content/../external01/page.html"), "a .. out of the content folder keeps them too");
    }

    if (argc > 3 && strcmp(argv[3], "-")) {
        std::string document = readFile(argv[3]);
        expect(document.find("if (settings().allowUniversalAccessFromFileURLs() || m_frame->loader().client().shouldForceUniversalAccessFromLocalURL(m_url))")
                != std::string::npos,
            "Document.cpp grants universal access the way universalAccess() does");
    }

    if (failures) {
        printf("%u failed\n", failures);
        return 1;
    }
    printf("local-access-test: ok\n");
    return 0;
}
