// What a server sees of the engine besides its user agent, for Google's sorry page: the TLS
// fingerprint of its ClientHello and the HTTP version it speaks, from an echo service. Then the
// cross-origin request Google's page makes on load, which fails on the console, with curl's log on.

#include "browsertest.h"
#include "driver.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <cstdlib>
#include <cstring>
#include <string>

namespace browsertest {

namespace {

void fingerprint()
{
    beginTest("fingerprint");
    TestView test;
    test.driver.load("https://tls.peet.ws/api/all", 30);
    std::string rest;
    // The answer is JSON, which the page shows as text. JA4's raw form splits into its version and
    // counts, then the ciphers, the extensions and the signature algorithms, each sorted.
    bool read = test.driver.run(
        "var answer = JSON.parse(document.body.innerText);"
        "var raw = answer.tls.ja4_r.split('_');"
        "console.log('tls ' + answer.tls.tls_version_negotiated + ' over ' + answer.http_version);"
        "console.log('ja4 ' + answer.tls.ja4);"
        "console.log('ja4 ciphers ' + raw[1]);"
        "console.log('ja4 extensions ' + raw[2]);"
        "console.log('ja4 signatures ' + raw[3]);"
        "console.log('ja3 ' + answer.tls.ja3_hash + ', peetprint ' + answer.tls.peetprint_hash);"
        "console.log('akamai ' + (answer.http2 ? answer.http2.akamai_fingerprint_hash : 'none'));"
        "console.log('extensions ' + answer.tls.extensions.map(function (extension) { return extension.name; }).join(', '));"
        "console.log('fingerprint read');",
        "fingerprint read", rest, 10);
    expect(read, "the echo service answers with the engine's fingerprint", test.driver.failure);
}

// Whether host resolves to something a connection could reach. A filtering resolver answers
// 0.0.0.0 for hosts it blocks, and a load to those fails before it starts.
bool resolvesToAddress(const char* host)
{
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* list = nullptr;
    if (getaddrinfo(host, "443", &hints, &list) || !list)
        return false;
    bool reachable = false;
    for (auto* entry = list; entry; entry = entry->ai_next) {
        if (entry->ai_family == AF_INET)
            reachable |= reinterpret_cast<sockaddr_in*>(entry->ai_addr)->sin_addr.s_addr != htonl(INADDR_ANY);
    }
    freeaddrinfo(list);
    return reachable;
}

// The OneGoogle bar's call on google.com: a POST with credentials and headers that need a
// preflight, from the page's own origin.
void googlePreflight()
{
    beginTest("googlepreflight");
    if (!resolvesToAddress("ogads-pa.clients6.google.com")) {
        logLine("SKIP googlepreflight: the network's DNS answers 0.0.0.0 or nothing for ogads-pa.clients6.google.com, so this check can't tell");
        return;
    }
    setenv("WEBKIT_CURL_VERBOSE", "1", 1);
    TestView test;
    test.view.loadHTML("<script>"
        "var request = new XMLHttpRequest();"
        "request.open('POST', 'https://ogads-pa.clients6.google.com/$rpc/google.internal.onegoogle.asyncdata.v1.AsyncDataService/GetAsyncData');"
        "request.withCredentials = true;"
        "request.setRequestHeader('Content-Type', 'application/json+protobuf');"
        "request.setRequestHeader('X-User-Agent', 'grpc-web-javascript/0.1');"
        "request.onload = function () { console.log('google ' + request.status); };"
        "request.onerror = function () { console.log('google error'); };"
        "request.send('[]');"
        "</script>", "https://www.google.com/");
    std::string rest;
    expect(test.driver.logged(0, "google ", rest, 30) && rest != "error", "the preflight goes through, whatever the answer", rest);
    unsetenv("WEBKIT_CURL_VERBOSE");
}

CheckSet network(1500, [] {
    fingerprint();
    googlePreflight();
});

} // namespace

} // namespace browsertest
