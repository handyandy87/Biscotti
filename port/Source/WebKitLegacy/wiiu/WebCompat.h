// Stand-ins for web APIs the engine is built without, for pages that call them without checking.
// Each one defines its name only when the page doesn't have it, and answers the way Safari does for
// a visitor who turned the feature down or has no such device. WebPage.cpp adds the chosen ones as
// a user script at document start in every frame. No WebCore types, so a Mac test builds it alone.

#pragma once

#include <cstring>
#include <string>

namespace WebCompat {

struct Shim {
    const char* name;
    const char* script;
};

// ES2017 only, and each body runs in its own try, so one that throws leaves the rest in.
inline constexpr Shim kShims[] = {
    // ENABLE_NOTIFICATIONS is off. Permission is denied, and a notification fires error.
    { "notification", R"JS(
if (!('Notification' in self)) {
    class Notification extends EventTarget {
        constructor(title, options) {
            super();
            options = options || {};
            this.title = String(title);
            this.body = options.body ? String(options.body) : '';
            this.tag = options.tag ? String(options.tag) : '';
            this.icon = options.icon ? String(options.icon) : '';
            this.data = options.data === undefined ? null : options.data;
            this.onclick = this.onshow = this.onclose = this.onerror = null;
            const notification = this;
            setTimeout(function () {
                const event = new Event('error');
                if (typeof notification.onerror === 'function')
                    notification.onerror(event);
                notification.dispatchEvent(event);
            }, 0);
        }
        close() { }
        static get permission() { return 'denied'; }
        static requestPermission(callback) {
            if (typeof callback === 'function')
                setTimeout(function () { callback('denied'); }, 0);
            return Promise.resolve('denied');
        }
    }
    Object.defineProperty(self, 'Notification', { value: Notification, writable: true, configurable: true });
}
)JS" },
    // ENABLE_GEOLOCATION is off. Every request gets PERMISSION_DENIED.
    { "geolocation", R"JS(
if (!navigator.geolocation) {
    const deny = function (error) {
        if (typeof error !== 'function')
            return;
        setTimeout(function () {
            error({ code: 1, message: 'User denied Geolocation', PERMISSION_DENIED: 1, POSITION_UNAVAILABLE: 2, TIMEOUT: 3 });
        }, 0);
    };
    let nextWatch = 1;
    const geolocation = {
        getCurrentPosition: function (success, error) { deny(error); },
        watchPosition: function (success, error) { deny(error); return nextWatch++; },
        clearWatch: function () { },
    };
    Object.defineProperty(Navigator.prototype, 'geolocation', { get: function () { return geolocation; }, configurable: true, enumerable: true });
}
)JS" },
    // ENABLE_SPEECH_SYNTHESIS is off. No voices, and speaking fires error on the utterance.
    { "speech", R"JS(
if (!('speechSynthesis' in self)) {
    class SpeechSynthesisUtterance extends EventTarget {
        constructor(text) {
            super();
            this.text = text === undefined ? '' : String(text);
            this.lang = '';
            this.voice = null;
            this.volume = 1;
            this.rate = 1;
            this.pitch = 1;
            this.onstart = this.onend = this.onerror = this.onpause = this.onresume = this.onmark = this.onboundary = null;
        }
    }
    const synthesis = new EventTarget();
    synthesis.pending = false;
    synthesis.speaking = false;
    synthesis.paused = false;
    synthesis.onvoiceschanged = null;
    synthesis.getVoices = function () { return []; };
    synthesis.speak = function (utterance) {
        setTimeout(function () {
            const event = new Event('error');
            event.utterance = utterance;
            event.error = 'synthesis-unavailable';
            if (typeof utterance.onerror === 'function')
                utterance.onerror(event);
            utterance.dispatchEvent(event);
        }, 0);
    };
    synthesis.cancel = synthesis.pause = synthesis.resume = function () { };
    Object.defineProperty(self, 'SpeechSynthesisUtterance', { value: SpeechSynthesisUtterance, writable: true, configurable: true });
    Object.defineProperty(self, 'speechSynthesis', { value: synthesis, writable: true, configurable: true });
}
)JS" },
    // ENABLE_MEDIA_STREAM is off. No devices, and asking for one is NotFoundError.
    { "mediadevices", R"JS(
if (!navigator.mediaDevices) {
    const devices = new EventTarget();
    devices.ondevicechange = null;
    devices.enumerateDevices = function () { return Promise.resolve([]); };
    devices.getSupportedConstraints = function () { return { }; };
    devices.getUserMedia = function () { return Promise.reject(new DOMException('Requested device not found', 'NotFoundError')); };
    devices.getDisplayMedia = function () { return Promise.reject(new DOMException('Not allowed', 'NotAllowedError')); };
    Object.defineProperty(Navigator.prototype, 'mediaDevices', { get: function () { return devices; }, configurable: true, enumerable: true });
}
)JS" },
};

inline constexpr unsigned kShimCount = sizeof(kShims) / sizeof(kShims[0]);

// WEBKIT_COMPAT_SHIMS: unset, empty, 0 or off is none, 1 or all is every shim, anything else is a
// comma list of names. An unknown name is skipped.
inline bool wanted(const char* value, const char* name)
{
    if (!value || !*value || !strcmp(value, "0") || !strcmp(value, "off"))
        return false;
    if (!strcmp(value, "1") || !strcmp(value, "all"))
        return true;
    size_t length = strlen(name);
    for (const char* start = value; *start;) {
        const char* end = strchr(start, ',');
        size_t size = end ? size_t(end - start) : strlen(start);
        if (size == length && !strncmp(start, name, length))
            return true;
        if (!end)
            break;
        start = end + 1;
    }
    return false;
}

// The names WEBKIT_COMPAT_SHIMS picks, comma separated, for the log line. Empty for none.
inline std::string names(const char* value)
{
    std::string list;
    for (auto& shim : kShims) {
        if (!wanted(value, shim.name))
            continue;
        if (!list.empty())
            list += ',';
        list += shim.name;
    }
    return list;
}

// One script holding every shim WEBKIT_COMPAT_SHIMS picks. Empty for none.
inline std::string script(const char* value)
{
    std::string source;
    for (auto& shim : kShims) {
        if (!wanted(value, shim.name))
            continue;
        source += "try {";
        source += shim.script;
        source += "} catch (e) { }\n";
    }
    if (source.empty())
        return source;
    return "(function () {\n" + source + "})();\n";
}

} // namespace WebCompat
