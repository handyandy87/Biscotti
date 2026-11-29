// Checks which Date: header ServerDateWiiU.h lets set the clock, against real curl: a request
// through an HTTP proxy that answers CONNECT with its own Date:, and one straight to the host.
// proxy-date-servers.py runs the proxy and the HTTPS host on 127.0.0.1.
//
//   proxy-date-test SERVERS_SCRIPT OUTDIR
//
// Exits 1 on any failure.

#include "ServerDateWiiU.h"

#include <curl/curl.h>

#include <cstdio>
#include <cstring>
#include <signal.h>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace {

unsigned failures = 0;

void check(bool ok, const std::string& what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
    if (!ok)
        ++failures;
}

const time_t proxyDate = curl_getdate("Mon, 01 Jan 2001 00:00:00 GMT", nullptr);
const time_t hostDate = curl_getdate("Tue, 02 Jan 2024 03:04:05 GMT", nullptr);

// What CurlRequest::didReceiveHeader does with each line, and every Date: line, which is what it
// took before.
struct Seen {
    CURL* handle { nullptr };
    WebCore::ServerDateWiiU date;
    std::vector<time_t> taken;
    std::vector<time_t> everyDate;
    int blocks { 0 };
};

size_t header(char* data, size_t size, size_t count, void* user)
{
    auto& seen = *static_cast<Seen*>(user);
    std::string line(data, size * count);
    if (line == "\r\n" || line == "\n") {
        ++seen.blocks;
        long code = 0;
        curl_easy_getinfo(seen.handle, CURLINFO_RESPONSE_CODE, &code);
        if (time_t date = seen.date.blockEnded(code))
            seen.taken.push_back(date);
    } else if (line.size() > 5 && !strncasecmp(line.c_str(), "date:", 5)) {
        time_t date = curl_getdate(line.substr(5).c_str(), nullptr);
        if (date > 0) {
            seen.date.sawDate(date);
            seen.everyDate.push_back(date);
        }
    }
    return size * count;
}

size_t body(char*, size_t size, size_t count, void*)
{
    return size * count;
}

bool fetch(const std::string& url, const std::string& proxy, const std::string& ca, Seen& seen)
{
    seen.handle = curl_easy_init();
    curl_easy_setopt(seen.handle, CURLOPT_URL, url.c_str());
    curl_easy_setopt(seen.handle, CURLOPT_PROXY, proxy.c_str());
    // Nothing in the environment sends 127.0.0.1 around the proxy.
    curl_easy_setopt(seen.handle, CURLOPT_NOPROXY, "");
    curl_easy_setopt(seen.handle, CURLOPT_CAINFO, ca.c_str());
    curl_easy_setopt(seen.handle, CURLOPT_HEADERFUNCTION, header);
    curl_easy_setopt(seen.handle, CURLOPT_HEADERDATA, &seen);
    curl_easy_setopt(seen.handle, CURLOPT_WRITEFUNCTION, body);
    curl_easy_setopt(seen.handle, CURLOPT_TIMEOUT, 10L);
    CURLcode result = curl_easy_perform(seen.handle);
    if (result != CURLE_OK)
        printf("        curl: %s\n", curl_easy_strerror(result));
    curl_easy_cleanup(seen.handle);
    return result == CURLE_OK;
}

void alone()
{
    printf("blocks on their own\n");
    WebCore::ServerDateWiiU date;
    date.sawDate(hostDate);
    check(!date.blockEnded(0), "a block that ends with no response code gives nothing");
    check(!date.blockEnded(200), "and the date it saw doesn't carry over to the next block");
    date.sawDate(hostDate);
    check(date.blockEnded(200) == hostDate, "a block with a response code gives its date");
    check(!date.blockEnded(200), "once");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: proxy-date-test SERVERS_SCRIPT OUTDIR\n");
        return 2;
    }
    alone();

    // The servers' stdin is a pipe held here, so they go when this does.
    int input[2], output[2];
    if (pipe(input) || pipe(output))
        return 2;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, input[0], 0);
    posix_spawn_file_actions_adddup2(&actions, output[1], 1);
    posix_spawn_file_actions_addclose(&actions, input[1]);
    posix_spawn_file_actions_addclose(&actions, output[0]);
    char python[] = "python3";
    char* arguments[] = { python, argv[1], argv[2], nullptr };
    pid_t servers = 0;
    int spawned = posix_spawnp(&servers, "python3", &actions, nullptr, arguments, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(input[0]);
    close(output[1]);
    check(!spawned, "the servers start");
    if (spawned)
        return 1;
    FILE* from = fdopen(output[0], "r");
    int proxyPort = 0, hostPort = 0;
    char ca[1024] = { };
    bool listening = from && fscanf(from, "PROXY %d ORIGIN %d CA %1023s", &proxyPort, &hostPort, ca) == 3;
    check(listening, "and listen");

    if (listening) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        std::string url = "https://localhost:" + std::to_string(hostPort) + "/";

        printf("through the proxy\n");
        Seen tunneled;
        check(fetch(url, "http://127.0.0.1:" + std::to_string(proxyPort), ca, tunneled), "the request goes through");
        check(tunneled.blocks == 2 && tunneled.everyDate.size() == 2 && tunneled.everyDate[0] == proxyDate,
            "curl hands over the CONNECT reply's block, Date: and all, then the host's: " + std::to_string(tunneled.blocks) + " blocks");
        check(tunneled.taken.size() == 1 && tunneled.taken[0] == hostDate, "only the host's Date: counts");

        printf("straight to the host\n");
        Seen direct;
        check(fetch(url, "", ca, direct), "the request goes through");
        check(direct.blocks == 1 && direct.taken.size() == 1 && direct.taken[0] == hostDate, "the host's Date: counts");
        curl_global_cleanup();
    }

    close(input[1]);
    if (from)
        fclose(from);
    kill(servers, SIGTERM);
    waitpid(servers, nullptr, 0);
    printf(failures ? "%u FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
