// A server that leaves its intermediate certificate out of the handshake fails verification with
// "unable to get local issuer certificate". Browsers fetch the missing certificate from the leaf's
// Authority Information Access extension. This does the same, and only in that case: it hooks the
// SSL_CTX's certificate verification, and when the first verification fails for a missing issuer
// it fetches the caIssuers URL of the certificate that has none and verifies again with what it got
// added as an untrusted intermediate, and again for the issuer of what it fetched if that is missing
// too. The chain still has to end at a root in the bundle, so a
// fetched certificate gets no trust of its own.
//
// Plain OpenSSL and libcurl, so the Mac test runs the same code.

#pragma once

#include <openssl/ssl.h>

namespace WebCore {
namespace TlsAia {

// What a fetch may use: http only, one certificate file of at most maxBytes, redirects only to
// http, and the whole thing over in timeoutMs.
constexpr long maxBytes = 64 * 1024;
constexpr long timeoutMs = 5000;
constexpr int maxRedirects = 2;
// How many certificates one verification may fetch for, each for the one the last pass found no
// issuer for.
constexpr int maxRounds = 3;
// A URL that failed isn't tried again for this long, since every request to a host with a bad
// AIA would wait out the timeout otherwise.
constexpr long failureHoldSeconds = 300;
constexpr unsigned maxCachedUrls = 32;

void setEnabled(bool);
bool enabled();

// Sets the verification hook on a context. Does nothing while disabled.
void install(SSL_CTX*);

// Forgets the fetched certificates and the failures. For the test.
void reset();

} // namespace TlsAia
} // namespace WebCore
