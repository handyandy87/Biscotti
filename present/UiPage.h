// How big an app draws its page and which layout it asks for, for every app that hosts a page. The
// GamePad shows the TV's picture at two thirds, so text that reads on the TV is small in the lap.
// <APP>_UI_SCALE makes everything on the page that much bigger, and <APP>_LAYOUT picks the page's
// tv or gamepad layout, which the page's own width rule only gives on a 480p set.
//
// The app puts pageQuery() on its start address, or runs zoomScript() on a page it doesn't own.
// Nothing here touches the engine, so a Mac test covers it.
//
// Provisional.

#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace Present {

// The range a scale may take. Past 1.25 the pages that have been tried break their layout.
constexpr double kMinUiScale = 1.0;
constexpr double kMaxUiScale = 1.25;

struct UiPageOptions {
    double scale { kMinUiScale };
    // "tv", "gamepad", or empty for the page's own width rule.
    std::string layout;
    // What to say in the log about a value that wasn't taken, empty when all was fine.
    std::string note;
};

// The scale text names: kMinUiScale to kMaxUiScale, and kMinUiScale without it or outside the range.
inline double parseUiScale(const char* text, std::string* note = nullptr)
{
    if (!text || !*text)
        return kMinUiScale;
    char* end = nullptr;
    double value = strtod(text, &end);
    if (end == text || *end || !(value >= kMinUiScale && value <= kMaxUiScale)) {
        if (note)
            *note = std::string(text) + " is not from 1.00 to 1.25, so 1";
        return kMinUiScale;
    }
    return value;
}

// "tv" or "gamepad", or empty for auto, an unset name and anything else.
inline std::string parseLayout(const char* text, std::string* note = nullptr)
{
    if (!text || !*text || !strcmp(text, "auto"))
        return std::string();
    if (!strcmp(text, "tv") || !strcmp(text, "gamepad"))
        return text;
    if (note)
        *note = std::string(text) + " is not tv, gamepad or auto, so auto";
    return std::string();
}

// The options from the environment: scaleName and layoutName are the app's own, such as
// REDDITU_UI_SCALE and REDDITU_LAYOUT. getenv is a parameter so a test can feed it.
template <class GetEnv>
UiPageOptions readUiPageOptions(GetEnv getEnv, const char* scaleName, const char* layoutName)
{
    UiPageOptions options;
    std::string scaleNote, layoutNote;
    options.scale = parseUiScale(getEnv(scaleName), &scaleNote);
    options.layout = parseLayout(getEnv(layoutName), &layoutNote);
    if (!scaleNote.empty())
        options.note = std::string(scaleName) + "=" + scaleNote;
    if (!layoutNote.empty())
        options.note += std::string(options.note.empty() ? "" : "; ") + layoutName + "=" + layoutNote;
    return options;
}

// What the page reads from its address: view=tv or view=gamepad, and scale=1.150. Empty for the
// defaults, so a page at its defaults loads from the address it always had.
inline std::string pageQuery(const UiPageOptions& options)
{
    std::string query;
    if (!options.layout.empty())
        query = "view=" + options.layout;
    if (options.scale > kMinUiScale) {
        char text[32];
        snprintf(text, sizeof(text), "scale=%.3f", options.scale);
        query += (query.empty() ? "" : "&") + std::string(text);
    }
    return query;
}

// url with the query added, ahead of any #fragment. An empty query leaves it as it is.
inline std::string withQuery(const std::string& url, const std::string& query)
{
    if (query.empty())
        return url;
    size_t hash = url.find('#');
    std::string head = hash == std::string::npos ? url : url.substr(0, hash);
    std::string tail = hash == std::string::npos ? std::string() : url.substr(hash);
    return head + (head.find('?') == std::string::npos ? "?" : "&") + query + tail;
}

// Script for a page the app doesn't own: it lays out as if the picture were scale times smaller. Empty
// at the minimum.
inline std::string zoomScript(double scale)
{
    if (!(scale > kMinUiScale))
        return std::string();
    char text[160];
    snprintf(text, sizeof(text), "document.documentElement.style.zoom=%.3f;", scale);
    return text;
}

} // namespace Present
