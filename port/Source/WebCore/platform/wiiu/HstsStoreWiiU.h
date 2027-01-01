// libcurl's HSTS cache, shared by every request handle and kept in a file. Stream handles don't
// take it: they run on the stream thread, and curl walks the cache unlocked when a handle closes. A host that sent
// Strict-Transport-Security over a verified https connection gets http:// requests to it made as
// https:// from then on, until the entry expires.
//
// The cache lives in memory, in the curl share. libcurl calls the read callback when a transfer
// starts, and the write callback with every entry each time a handle closes. The write callback
// turns them into a file and hands it to a save function, the SD card writer on the console, only
// when the hosts changed or an expiry moved a day, so a request doesn't cost a file write. No
// file is opened on the engine thread.
//
// Plain libcurl, so the Mac test runs the same code.

#pragma once

#include <curl/curl.h>

#include <cstddef>

namespace WebCore {
namespace HstsStore {

// Most hosts the file holds, loaded or saved. Past it the oldest go.
constexpr unsigned maxEntries = 512;
// Most bytes of the file that are read.
constexpr size_t maxFileBytes = 64 * 1024;
// An expiry that moves less than this isn't saved on its own.
constexpr long long resaveSeconds = 24 * 60 * 60;

using SaveFunction = void (*)(const char* path, const void* data, size_t length);

// Where the file is, and what saves it. A null path keeps the cache in memory only.
void configure(const char* path, SaveFunction);

void setEnabled(bool);
bool enabled();

// Adds the cache to a share. Does nothing while disabled.
void share(CURLSH*);

// Sets the callbacks on a handle. Does nothing while disabled.
void attach(CURL*);

// Sets up an engine handle: a request handle gets the share, when there is one, and the callbacks.
// A stream handle gets neither.
void setUpHandle(CURL*, CURLSH* share, bool stream);

// Empties the file and keeps the hosts known now out of it. curl can't drop them from its share, so
// requests to them stay on https until the app closes. One that sends the header again goes back in.
void forgetHosts();

// Forgets what was loaded and what was last saved. For the test.
void reset();

} // namespace HstsStore
} // namespace WebCore
