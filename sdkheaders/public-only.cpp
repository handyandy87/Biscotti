// What an app sees by default: Biscotti.h and BiscottiBrowsing.h build on their own, with no WebKit
// header, and leave BiscottiInternal.h out, which the playerHealth below would clash with.

#include "BiscottiBrowsing.h"

static_assert(BISCOTTI_VERSION == BISCOTTI_VERSION_MAJOR * 10000 + BISCOTTI_VERSION_MINOR * 100 + BISCOTTI_VERSION_PATCH);
static_assert(BISCOTTI_VERSION >= 100, "0.1.0 is the first");

namespace Biscotti {
int playerHealth;
}

int (*versionCall)() = Biscotti::version;
const char* (*versionStringCall)() = Biscotti::versionString;
void (*initializeCall)(const std::string&, const std::string&, const std::function<void(const std::string&)>&) = Biscotti::initialize;
void (*deleteCookiesCall)() = Biscotti::deleteCookies;

int main()
{
    Biscotti::ViewClient client;
    Biscotti::TabClient tabClient;
    return Biscotti::playerHealth + (client.titleChanged ? 1 : 0) + (tabClient.progress ? 1 : 0);
}
