// Mac checks for CompatLog.h: the origin cut, the message reading, the hostile messages that must
// leave nothing of themselves in the log, and the ring's cap.
//
//   make compatlog-test

#include "CompatLog.h"

#include <cstdio>
#include <string>

using namespace Biscotti::CompatLog;

static int failures;

static void check(bool ok, const char* name)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        ++failures;
}

static bool contains(const std::string& text, const char* piece)
{
    return text.find(piece) != std::string::npos;
}

int main()
{
    check(originOf("https://Example.COM/a/b?token=abc#frag") == "https://example.com", "path, query and fragment come off");
    check(originOf("http://user:secret@host.test:8080/x") == "http://host.test", "user info and port come off");
    check(originOf("https://host.test?q=1") == "https://host.test", "a query right after the host comes off");
    check(originOf("https://host.test\\evil@other.test/") == "https://host.test", "a backslash ends the authority");
    check(originOf("data:text/html,<script>secret</script>") == "data:", "a data URL is just data:");
    check(originOf("about:blank") == "about:", "about:");
    check(originOf("file:///vol/content/x.html") == "file:", "file:");
    check(originOf("ftp://host.test/") == "other", "an odd scheme is other");
    check(originOf("https://ho st.test/") == "other", "a space in the host is other");
    check(originOf("https://[::1]/") == "other", "an IPv6 host is other");
    check(originOf("") == "other", "empty is other");
    check(originOf("https://" + std::string(200, 'a') + ".test/") == "other", "a long host is other");
    check(originOf("https:///path") == "other", "no host is other");

    Finding f;
    check(classify("TypeError: crypto.randomUUID is not a function. (In 'crypto.randomUUID()', 'crypto.randomUUID' is undefined)", f)
            && f.errorClass == "TypeError" && f.category == "not-a-function" && f.name == "crypto.randomUUID",
        "a known missing function is named");
    check(classify("TypeError: mySecretHelper is not a function", f) && f.name == "-", "a page's own function isn't named");
    check(classify("ReferenceError: Can't find variable: structuredClone", f) && f.category == "undefined-variable" && f.name == "structuredClone",
        "a known missing variable is named");
    check(classify("ReferenceError: Can't find variable: userSessionToken", f) && f.name == "-", "an unknown variable isn't named");
    check(classify("Unhandled Promise Rejection: TypeError: undefined is not an object (evaluating 'a.b')", f)
            && f.errorClass == "TypeError" && f.category == "bad-value",
        "a rejection reads as its class");
    check(classify("SyntaxError: Unexpected token '}'", f) && f.category == "syntax", "syntax error");
    check(classify("RangeError: Maximum call stack size exceeded.", f) && f.category == "range", "range error");
    check(classify("TypeError: weird thing", f) && f.category == "other", "an unknown TypeError is other");
    check(!classify("Failed to load resource: the server responded with a status of 404", f), "a load failure isn't a script error");
    check(!classify("random text TypeError: x is not a function", f), "the class has to start the message");
    check(!classify("", f), "empty message");
    check(!classify("TypeError", f), "a bare class name");
    check(classify("biscotti-feature: missing ResizeObserver\n", f) && f.errorClass == "Feature" && f.name == "ResizeObserver", "a feature check");
    check(!classify("biscotti-feature: missing evilSite.com/steal?cookie=1", f), "a feature check with an unknown name");

    // Hostile messages: everything in them that isn't on the lists must stay out of the output.
    {
        Ring ring;
        const char* hostile[] = {
            "TypeError: https://bank.example/account?session=SECRET123&token=abc is not a function",
            "TypeError: document.cookie='sid=COOKIEVALUE' is not a function",
            "ReferenceError: Can't find variable: password_SECRET456",
            "TypeError: undefined is not an object (evaluating 'user.email') alice@example.com 4111111111111111",
            "SyntaxError: Unexpected token 'Bearer eyJhbGciOiJIUzI1NiJ9.PAYLOAD.SIG'",
        };
        for (const char* message : hostile)
            ring.note("https://Site.Example/private/path?auth=URLSECRET", true, message);
        std::string text = ring.render();
        check(ring.size() == 4, "hostile messages logged by class, repeats merged");
        check(!contains(text, "SECRET") && !contains(text, "COOKIE") && !contains(text, "token") && !contains(text, "alice")
                && !contains(text, "4111") && !contains(text, "Bearer") && !contains(text, "private") && !contains(text, "auth="),
            "no hostile text in the output");
        check(contains(text, "https://site.example "), "origin only");
        std::string huge = "TypeError: " + std::string(1000000, 'x') + " is not a function";
        check(ring.note("https://a.test/", true, huge) && !contains(ring.render(), "xxxx"), "a megabyte message copies nothing");
        std::string late = std::string(600, ' ') + "TypeError: x";
        check(!ring.note("https://a.test/", true, late), "a message that starts late is skipped");
        check(!ring.note("https://a.test/", false, "TypeError: x is not a function"), "a non-error level isn't logged");
        // Every output line is made of the fixed vocabulary only.
        size_t longest = 0, pos = 0;
        while (pos < text.size()) {
            size_t end = text.find('\n', pos);
            longest = std::max(longest, end - pos);
            pos = end + 1;
        }
        check(longest < 200, "lines stay short");
    }

    // The ring: repeats count, the cap holds, the oldest goes first.
    {
        Ring ring;
        for (int i = 0; i < 5; ++i)
            ring.note("https://a.test/x", true, "TypeError: fetch is not a function");
        check(ring.size() == 1 && ring.entries()[0].count == 5, "repeats count in one entry");
        check(contains(ring.render(), "https://a.test TypeError not-a-function fetch x5"), "the line's shape");
        for (size_t i = 0; i < kMaxEntries * 3; ++i)
            ring.note("https://h" + std::to_string(i) + ".test/", true, "TypeError: boom is not a function");
        check(ring.size() == kMaxEntries, "the ring stops at its cap");
        check(ring.evicted() == kMaxEntries * 3 + 1 - kMaxEntries, "evictions are counted");
        check(!contains(ring.render(), "https://a.test "), "the oldest entry went first");
        check(contains(ring.render(), "https://h383.test "), "the newest is kept");
        check(ring.render().size() < 32 * 1024, "the file stays small");
        check(ring.render().compare(0, 16, "# compat log v1,") == 0, "header line");
        Ring counted;
        for (unsigned i = 0; i < 3; ++i)
            counted.note("https://z.test/", true, "Failed to load resource");
        check(counted.ignored() == 3 && counted.size() == 0, "ignored messages are counted");
    }

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
