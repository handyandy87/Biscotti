// Mac checks of ConsoleProxy.h: what the getter returns for a proxy that's on, one that's off and
// one with only a port, and that the system's answer on the Mac is off.
#include "ConsoleProxy.h"

#include <cstdio>

using namespace Biscotti::Net;

static int failures;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

int main()
{
    CHECK(!consoleProxy().enabled);
    CHECK(consoleProxy().url().empty());

    setConsoleProxySource([] { return ConsoleProxy { true, "proxy.example", 8080 }; });
    CHECK(consoleProxy().enabled);
    CHECK(consoleProxy().host == "proxy.example");
    CHECK(consoleProxy().port == 8080);
    CHECK(consoleProxy().usable());
    CHECK(consoleProxy().url() == "http://proxy.example:8080");

    setConsoleProxySource([] { return ConsoleProxy { false, "proxy.example", 8080 }; });
    CHECK(!consoleProxy().usable());
    CHECK(consoleProxy().url().empty());

    setConsoleProxySource([] { return ConsoleProxy { true, "", 8080 }; });
    CHECK(!consoleProxy().usable());
    CHECK(consoleProxy().url().empty());

    setConsoleProxySource([] { return ConsoleProxy { true, "proxy.example", 0 }; });
    CHECK(!consoleProxy().usable());
    CHECK(consoleProxy().url().empty());

    setConsoleProxySource([] { return ConsoleProxy { true, "proxy.example", 70000 }; });
    CHECK(!consoleProxy().usable());

    setConsoleProxySource({ });
    CHECK(!consoleProxy().enabled);

    std::printf(failures ? "console-proxy-test: %d failed\n" : "console-proxy-test: ok\n", failures);
    return failures ? 1 : 0;
}
