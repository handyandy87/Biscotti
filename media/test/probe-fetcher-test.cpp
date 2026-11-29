// ProbeFetcher.h on the Mac:
//
//   probe-fetcher-test
//
// The probe's fetcher sets its sockets up like the player's (-1, the player's own sizing), takes
// PLAYER_RECEIVE_BUFFER over that, and carries the player's limits. Exits 1 on any failure.

#include "ProbeFetcher.h"

#include <cstdio>
#include <cstdlib>

namespace {

unsigned failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        ++failures;
        printf("FAIL: %s\n", what);
    }
}

} // namespace

int main()
{
    unsetenv("PLAYER_RECEIVE_BUFFER");
    auto options = Media::probeFetcherOptions("roots.pem", "agent");
    check(options.receiveBuffer == -1, "the probe's sockets take the player's sizing by default");
    check(options.caFile == "roots.pem" && options.userAgent == "agent", "roots and agent carry over");
    check(options.connectSeconds == 8 && options.stallSeconds == 5, "the player's limits");

    setenv("PLAYER_RECEIVE_BUFFER", "0", 1);
    check(Media::probeFetcherOptions("", "").receiveBuffer == 0, "PLAYER_RECEIVE_BUFFER=0 leaves the system's buffer");
    setenv("PLAYER_RECEIVE_BUFFER", "65536", 1);
    check(Media::probeFetcherOptions("", "").receiveBuffer == 65536, "PLAYER_RECEIVE_BUFFER sets the size");

    printf(failures ? "probe-fetcher-test failed\n" : "probe-fetcher-test passed\n");
    return failures ? 1 : 0;
}
