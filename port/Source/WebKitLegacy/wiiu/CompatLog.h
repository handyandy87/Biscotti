// The compat log: which pages throw which kinds of script errors, kept in a small ring and written
// to compat.log. A line holds the page's origin (scheme and host), an error class, a category and
// a name, all from fixed lists, and a count. The page's own message text, URLs, paths, queries and
// values never get stored: the message is only matched against the fixed lists, and nothing of it
// is copied. Plain C++ so the Mac can test it. One thread only.

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace Biscotti {
namespace CompatLog {

// Entries kept. When a new tuple arrives with the ring full, the one seen longest ago goes.
constexpr size_t kMaxEntries = 128;
// An origin longer than this is logged as "other".
constexpr size_t kMaxOriginLength = 80;
// Messages are only read as far as this, so a huge one costs a fixed amount.
constexpr size_t kMaxMessageScan = 512;
constexpr unsigned kMaxCount = 999999;

// Identifiers a page may be named as missing: built-ins and web APIs the 2.50 engine might lack.
// Anything else is logged with the name "-". Sorted.
inline const char* const kKnownNames[] = {
    "AbortSignal.any", "AbortSignal.timeout", "Array.fromAsync", "Array.prototype.at",
    "Array.prototype.findLast", "Array.prototype.toSorted", "AudioContext", "BroadcastChannel",
    "CSS.supports", "CompressionStream", "CustomElements", "DecompressionStream", "EventSource",
    "FinalizationRegistry", "Intl.DurationFormat", "Intl.Segmenter", "IntersectionObserver",
    "Iterator.from", "MediaSource", "MutationObserver", "Navigator.share", "Notification",
    "Object.fromEntries", "Object.groupBy", "OffscreenCanvas", "Promise.withResolvers",
    "ReadableStream", "ResizeObserver", "SharedWorker", "String.prototype.replaceAll",
    "Temporal", "TextDecoder", "TextEncoder", "URL.canParse", "URLPattern", "WebAssembly",
    "WebSocket", "Worker", "WritableStream", "bigint", "caches", "crypto.getRandomValues",
    "crypto.randomUUID", "crypto.subtle", "customElements", "fetch", "indexedDB", "navigator.clipboard",
    "navigator.gpu", "navigator.mediaCapabilities", "navigator.mediaDevices", "navigator.serviceWorker",
    "queueMicrotask", "requestIdleCallback", "scheduler.postTask", "structuredClone", "window.matchMedia",
};

inline bool knownName(std::string_view name)
{
    for (const char* known : kKnownNames) {
        if (name == known)
            return true;
    }
    return false;
}

// "scheme://host" in lower case from a page URL, with no user info, port, path, query or fragment.
// data:, about:, file: and blob: give "data:" and so on. Anything else, or a host with a character
// outside letters, digits, dots and hyphens, or a host past kMaxOriginLength, gives "other".
inline std::string originOf(std::string_view url)
{
    auto lower = [](char c) { return (c >= 'A' && c <= 'Z') ? char(c + 32) : c; };
    size_t colon = url.find(':');
    if (colon == std::string_view::npos || colon == 0 || colon > 10)
        return "other";
    std::string scheme;
    for (size_t i = 0; i < colon; ++i) {
        char c = lower(url[i]);
        bool ok = (c >= 'a' && c <= 'z') || (i && ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.'));
        if (!ok)
            return "other";
        scheme += c;
    }
    if (scheme == "data" || scheme == "about" || scheme == "file" || scheme == "blob")
        return scheme + ":";
    if (scheme != "http" && scheme != "https")
        return "other";
    std::string_view rest = url.substr(colon + 1);
    if (rest.substr(0, 2) != "//")
        return "other";
    rest.remove_prefix(2);
    size_t end = rest.find_first_of("/?#\\");
    std::string_view authority = rest.substr(0, end);
    size_t at = authority.rfind('@');
    if (at != std::string_view::npos)
        authority.remove_prefix(at + 1);
    size_t portColon = authority.find(':');
    if (portColon != std::string_view::npos)
        authority = authority.substr(0, portColon);
    if (authority.empty())
        return "other";
    std::string host;
    for (char raw : authority) {
        char c = lower(raw);
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
        if (!ok)
            return "other";
        host += c;
    }
    std::string origin = scheme + "://" + host;
    return origin.size() > kMaxOriginLength ? "other" : origin;
}

struct Finding {
    std::string errorClass;
    std::string category;
    std::string name;
};

inline bool startsWith(std::string_view text, std::string_view prefix)
{
    return text.substr(0, prefix.size()) == prefix;
}

// The expression before a phrase such as " is not a function", when it is one of kKnownNames.
inline std::string nameBefore(std::string_view message, std::string_view phrase)
{
    size_t at = message.find(phrase);
    if (at == std::string_view::npos)
        return "-";
    std::string_view head = message.substr(0, at);
    size_t start = head.find_last_of(" '\"(:");
    std::string_view expression = start == std::string_view::npos ? head : head.substr(start + 1);
    return knownName(expression) ? std::string(expression) : "-";
}

// Reads a console message the way JavaScriptCore words it. Returns false for a message that isn't
// a script error from the fixed list, which then isn't logged. Only what matches the lists comes
// out, never any of the text.
inline bool classify(std::string_view rawMessage, Finding& out)
{
    std::string_view message = rawMessage.substr(0, kMaxMessageScan);

    // A page's own feature check, the form the probe writes with console.error.
    constexpr std::string_view missing = "biscotti-feature: missing ";
    if (startsWith(message, missing)) {
        std::string_view name = message.substr(missing.size());
        while (!name.empty() && (name.back() == ' ' || name.back() == '\n' || name.back() == '\r'))
            name.remove_suffix(1);
        if (!knownName(name))
            return false;
        out = { "Feature", "missing", std::string(name) };
        return true;
    }

    constexpr std::string_view rejection = "Unhandled Promise Rejection: ";
    if (startsWith(message, rejection))
        message.remove_prefix(rejection.size());

    static const char* const classes[] = { "TypeError", "ReferenceError", "SyntaxError", "RangeError", "EvalError", "URIError" };
    const char* found = nullptr;
    for (const char* name : classes) {
        size_t length = strlen(name);
        if (startsWith(message, name) && message.size() > length && message[length] == ':') {
            found = name;
            break;
        }
    }
    if (!found)
        return false;
    out.errorClass = found;
    out.name = "-";

    auto has = [&](std::string_view phrase) { return message.find(phrase) != std::string_view::npos; };
    if (has("is not a function")) {
        out.category = "not-a-function";
        out.name = nameBefore(message, " is not a function");
    } else if (has("is not a constructor")) {
        out.category = "not-a-constructor";
        out.name = nameBefore(message, " is not a constructor");
    } else if (has("Can't find variable: ")) {
        out.category = "undefined-variable";
        size_t at = message.find("Can't find variable: ") + strlen("Can't find variable: ");
        std::string_view variable = message.substr(at);
        while (!variable.empty() && (variable.back() == ' ' || variable.back() == '\n'))
            variable.remove_suffix(1);
        out.name = knownName(variable) ? std::string(variable) : "-";
    } else if (has("is not an object") || has("is undefined") || has("is null") || has("Cannot read properties") || has("Cannot access")) {
        out.category = "bad-value";
    } else if (!strcmp(found, "SyntaxError")) {
        out.category = "syntax";
    } else if (!strcmp(found, "RangeError")) {
        out.category = "range";
    } else {
        out.category = "other";
    }
    return true;
}

class Ring {
public:
    struct Entry {
        std::string origin;
        std::string errorClass;
        std::string category;
        std::string name;
        unsigned count { 0 };
        uint64_t lastSeen { 0 };
    };

    // Takes one console message from the page at pageURL. Only error-level messages count.
    // Returns true when the ring changed.
    bool note(std::string_view pageURL, bool isError, std::string_view message)
    {
        if (!isError)
            return false;
        Finding finding;
        if (!classify(message, finding)) {
            ++m_ignored;
            return false;
        }
        add(originOf(pageURL), finding);
        return true;
    }

    void add(const std::string& origin, const Finding& finding)
    {
        ++m_clock;
        for (auto& entry : m_entries) {
            if (entry.origin == origin && entry.errorClass == finding.errorClass && entry.category == finding.category && entry.name == finding.name) {
                if (entry.count < kMaxCount)
                    ++entry.count;
                entry.lastSeen = m_clock;
                return;
            }
        }
        if (m_entries.size() >= kMaxEntries) {
            auto oldest = std::min_element(m_entries.begin(), m_entries.end(), [](const Entry& a, const Entry& b) { return a.lastSeen < b.lastSeen; });
            m_entries.erase(oldest);
            ++m_evicted;
        }
        m_entries.push_back({ origin, finding.errorClass, finding.category, finding.name, 1, m_clock });
    }

    size_t size() const { return m_entries.size(); }
    unsigned ignored() const { return m_ignored; }
    unsigned evicted() const { return m_evicted; }
    const std::vector<Entry>& entries() const { return m_entries; }

    // The file's text: one header line, then "origin class category name xN" per entry, newest
    // first. At most kMaxEntries + 1 lines of under 200 bytes each.
    std::string render() const
    {
        std::string text = "# compat log v1, " + std::to_string(m_entries.size()) + " entries, " + std::to_string(m_ignored)
            + " messages not logged, " + std::to_string(m_evicted) + " entries dropped\n";
        std::vector<const Entry*> order;
        for (auto& entry : m_entries)
            order.push_back(&entry);
        std::sort(order.begin(), order.end(), [](const Entry* a, const Entry* b) { return a->lastSeen > b->lastSeen; });
        for (const Entry* entry : order)
            text += entry->origin + " " + entry->errorClass + " " + entry->category + " " + entry->name + " x" + std::to_string(entry->count) + "\n";
        return text;
    }

private:
    std::vector<Entry> m_entries;
    uint64_t m_clock { 0 };
    unsigned m_ignored { 0 };
    unsigned m_evicted { 0 };
};

} // namespace CompatLog
} // namespace Biscotti
