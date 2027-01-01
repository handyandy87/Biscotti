#include "HstsStoreWiiU.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace WebCore {
namespace HstsStore {

namespace {

struct Host {
    std::string name;
    std::string expire;
    bool subdomains { false };
};

// -1 until the switch is read, then 0 or 1.
std::atomic<int> s_state { -1 };
std::atomic_flag s_lock = ATOMIC_FLAG_INIT;
std::string s_path;
SaveFunction s_save { nullptr };
std::vector<Host> s_loading;
size_t s_cursor { 0 };
bool s_read { false };
bool s_loaded { false };
std::vector<Host> s_saved;
std::vector<Host> s_collecting;
// curl's whole list as it last gave it, and the hosts forgetHosts keeps out of the file.
std::vector<Host> s_listed;
std::vector<Host> s_forgotten;

struct Guard {
    Guard() { while (s_lock.test_and_set(std::memory_order_acquire)) { } }
    ~Guard() { s_lock.clear(std::memory_order_release); }
};

// The seconds since 1970 in curl's "YYYYMMDD HH:MM:SS" (UTC), or a large number for "unlimited".
long long expireSeconds(const std::string& expire)
{
    struct tm parts = { };
    if (expire.size() != 17 || sscanf(expire.c_str(), "%4d%2d%2d %2d:%2d:%2d", &parts.tm_year, &parts.tm_mon, &parts.tm_mday, &parts.tm_hour, &parts.tm_min, &parts.tm_sec) != 6)
        return 1LL << 40;
    long long year = parts.tm_year;
    long long month = parts.tm_mon;
    // Days from civil, so there's no timegm to depend on.
    year -= month <= 2;
    long long era = (year >= 0 ? year : year - 399) / 400;
    long long yoe = year - era * 400;
    long long doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + parts.tm_mday - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = era * 146097 + doe - 719468;
    return days * 86400 + parts.tm_hour * 3600 + parts.tm_min * 60 + parts.tm_sec;
}

// A line is curl's own format, [.]host "YYYYMMDD HH:MM:SS", and a leading dot means the subdomains
// are included too. Lines that don't parse are skipped.
void parseFile(const std::string& text, std::vector<Host>& hosts)
{
    size_t position = 0;
    while (position < text.size()) {
        size_t end = text.find('\n', position);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(position, end - position);
        position = end + 1;
        if (line.empty() || line[0] == '#')
            continue;
        size_t quote = line.find('"');
        size_t closing = quote == std::string::npos ? quote : line.find('"', quote + 1);
        if (quote == std::string::npos || closing == std::string::npos || quote < 2)
            continue;
        Host host;
        host.name = line.substr(0, quote - 1);
        host.expire = line.substr(quote + 1, closing - quote - 1);
        if (!host.name.empty() && host.name[0] == '.') {
            host.name.erase(0, 1);
            host.subdomains = true;
        }
        if (host.name.empty() || host.name.size() > 253)
            continue;
        hosts.push_back(std::move(host));
    }
    // A file is oldest first, so what's over the cap is the oldest.
    if (hosts.size() > maxEntries)
        hosts.erase(hosts.begin(), hosts.begin() + (hosts.size() - maxEntries));
}

std::string serialize(const std::vector<Host>& hosts)
{
    std::string text = "# Hosts that asked for https only.\n";
    for (auto& host : hosts) {
        text += host.subdomains ? "." : "";
        text += host.name;
        text += " \"";
        text += host.expire;
        text += "\"\n";
    }
    return text;
}

// Whether forgetHosts dropped this host and it hasn't sent the header since, which moves its expiry.
bool forgotten(const Host& host)
{
    for (auto& entry : s_forgotten) {
        if (entry.name == host.name && entry.expire == host.expire)
            return true;
    }
    return false;
}

bool changed(const std::vector<Host>& now)
{
    if (now.size() != s_saved.size())
        return true;
    for (size_t i = 0; i < now.size(); ++i) {
        if (now[i].name != s_saved[i].name || now[i].subdomains != s_saved[i].subdomains)
            return true;
        long long moved = expireSeconds(now[i].expire) - expireSeconds(s_saved[i].expire);
        if (moved >= resaveSeconds || moved <= -resaveSeconds)
            return true;
    }
    return false;
}

CURLSTScode readCallback(CURL*, struct curl_hstsentry* entry, void*)
{
    Guard guard;
    if (s_loaded)
        return CURLSTS_DONE;
    if (!s_read) {
        s_read = true;
        s_loading.clear();
        s_cursor = 0;
        if (!s_path.empty()) {
            if (FILE* file = fopen(s_path.c_str(), "rb")) {
                std::string text(maxFileBytes, '\0');
                text.resize(fread(&text[0], 1, maxFileBytes, file));
                fclose(file);
                parseFile(text, s_loading);
            }
        }
    }
    // An entry that doesn't fit curl's buffers is skipped: an OK with an empty name stops the load.
    while (s_cursor < s_loading.size()) {
        const Host& host = s_loading[s_cursor++];
        if (host.name.size() >= entry->namelen || host.expire.size() >= sizeof(entry->expire))
            continue;
        memcpy(entry->name, host.name.c_str(), host.name.size() + 1);
        memcpy(entry->expire, host.expire.c_str(), host.expire.size() + 1);
        entry->includeSubDomains = host.subdomains;
        return CURLSTS_OK;
    }
    s_loaded = true;
    s_saved = s_loading;
    s_loading.clear();
    return CURLSTS_DONE;
}

CURLSTScode writeCallback(CURL*, struct curl_hstsentry* entry, struct curl_index* count, void*)
{
    Guard guard;
    if (count->index == 0)
        s_collecting.clear();
    // curl lists the oldest first, so the newest maxEntries are the last ones.
    if (count->index + maxEntries >= count->total) {
        Host host;
        host.name = entry->name;
        host.expire = entry->expire;
        host.subdomains = entry->includeSubDomains;
        s_collecting.push_back(std::move(host));
    }
    if (count->index + 1 < count->total)
        return CURLSTS_OK;

    s_listed = s_collecting;
    s_collecting.erase(std::remove_if(s_collecting.begin(), s_collecting.end(), forgotten), s_collecting.end());
    if (s_save && !s_path.empty() && s_loaded && changed(s_collecting)) {
        std::string text = serialize(s_collecting);
        s_save(s_path.c_str(), text.data(), text.size());
        s_saved = s_collecting;
    }
    return CURLSTS_DONE;
}

} // namespace

void configure(const char* path, SaveFunction save)
{
    Guard guard;
    s_path = path ? path : "";
    s_save = save;
}

void setEnabled(bool on) { s_state = on ? 1 : 0; }

// On unless the switch is 0 or off.
bool enabled()
{
    if (s_state < 0) {
        const char* value = getenv("WEBKIT_HSTS");
        s_state = !value || (strcmp(value, "0") && strcmp(value, "off")) ? 1 : 0;
    }
    return s_state == 1;
}

void share(CURLSH* handle)
{
    if (enabled())
        curl_share_setopt(handle, CURLSHOPT_SHARE, CURL_LOCK_DATA_HSTS);
}

void attach(CURL* handle)
{
    if (!enabled())
        return;
    curl_easy_setopt(handle, CURLOPT_HSTS_CTRL, static_cast<long>(CURLHSTS_ENABLE));
    curl_easy_setopt(handle, CURLOPT_HSTSREADFUNCTION, readCallback);
    curl_easy_setopt(handle, CURLOPT_HSTSWRITEFUNCTION, writeCallback);
}

void setUpHandle(CURL* handle, CURLSH* share, bool stream)
{
    if (stream)
        return;
    if (share)
        curl_easy_setopt(handle, CURLOPT_SHARE, share);
    attach(handle);
}

void forgetHosts()
{
    Guard guard;
    // Nothing more is read from the file. What was read is in curl's list already or never will be.
    for (auto* hosts : { &s_loading, &s_saved, &s_listed }) {
        s_forgotten.insert(s_forgotten.end(), hosts->begin(), hosts->end());
        hosts->clear();
    }
    s_cursor = 0;
    s_read = true;
    if (s_save && !s_path.empty()) {
        std::string text = serialize({ });
        s_save(s_path.c_str(), text.data(), text.size());
    }
}

void reset()
{
    Guard guard;
    s_listed.clear();
    s_forgotten.clear();
    s_loading.clear();
    s_saved.clear();
    s_collecting.clear();
    s_cursor = 0;
    s_read = false;
    s_loaded = false;
}

} // namespace HstsStore
} // namespace WebCore
