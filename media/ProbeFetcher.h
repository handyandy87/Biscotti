// The options for the router's probe fetcher, which gets a stream's master and media playlists
// whole. It sets its sockets up the way the player's do, since a long playlist over the console's
// 8 KB default window takes seconds; PLAYER_RECEIVE_BUFFER=0 leaves them the system's.
//
// Internal.

#pragma once

#include "CurlFetcher.h"

#include <cstdlib>
#include <string>

namespace Media {

inline CurlFetcher::Options probeFetcherOptions(const std::string& caFile, const std::string& userAgent)
{
    CurlFetcher::Options options;
    options.caFile = caFile;
    options.userAgent = userAgent;
    // The same limits as the players': 5 s without a byte is better tried again on a new connection.
    options.connectSeconds = 8;
    options.stallSeconds = 5;
    options.receiveBuffer = -1;
    if (const char* value = getenv("PLAYER_RECEIVE_BUFFER"))
        options.receiveBuffer = atoi(value);
    return options;
}

} // namespace Media
