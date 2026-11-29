// The Spotify ConnectU screensaver's card, drawn with cairo: the album art square on the left and
// the title, artist and album to its right, the Spotify logo small below them. Plain cairo and the
// standard library, so the console and the Mac build it the same way.

#pragma once

#include "Idle.h"

#include <cairo.h>

#include <cstdint>
#include <string>
#include <vector>

namespace Present {

// The card's width over its height.
constexpr float kIdleCardAspect = 2.6f;

// The card's width over the screen's.
constexpr float kIdleCardShare = 0.5f;

// The card at width x height, premultiplied ARGB32 as cairo makes it, or null if cairo couldn't
// make the surface. art is the album art, any size, and null shows the placeholder. logo is the
// Spotify logo (the mark on the left, then the wordmark) and may be null. The title is bold, the
// artist and album follow, each wrapped on spaces to at most two lines, the last cut to the room
// with "..." on a code point boundary. The text shrinks together until all the lines and the logo fit.
// An empty title draws the placeholder and "Nothing playing". The background stays transparent,
// so the screensaver's black shows. The caller destroys the surface.
cairo_surface_t* drawIdleCard(const IdleCard& card, cairo_surface_t* art, cairo_surface_t* logo, int width, int height);

// The clock's width over its height.
constexpr float kIdleClockAspect = 2.4f;

// The clock at width x height: the time large and centered with the date under it, white on a
// transparent background, premultiplied ARGB32. Either text is cut to the room with "..." and an
// empty one draws nothing. Null if cairo couldn't make the surface. The caller destroys it.
cairo_surface_t* drawIdleClock(const std::string& time, const std::string& date, int width, int height);

// A short notice at width x height: the headline large and white with the reason and then the hint
// under it in gray, each cut to the room with "..." and an empty one drawing nothing. Transparent background,
// premultiplied ARGB32. Null if cairo couldn't make the surface. The caller destroys it.
cairo_surface_t* drawNotice(const std::string& headline, const std::string& reason, const std::string& hint, int width, int height);

// A dark tile size x size with the Spotify mark in it, for no art, art that failed and no track.
// The mark is the logo's left square, as tall as the logo. logo may be null, which leaves the
// bare tile.
cairo_surface_t* drawIdlePlaceholder(cairo_surface_t* logo, int size);

// The surface as straight-alpha bytes R, G, B, A in memory order, width * height * 4 of them, for
// Screen::addTexture. Empty if the surface isn't ARGB32 or RGB24.
std::vector<uint8_t> idleRGBA(cairo_surface_t* surface, int& width, int& height);

// A PNG file or the bytes of one as straight-alpha RGBA, scaled down to fit maxWidth x maxHeight
// keeping its aspect when it's bigger and left alone when it isn't. False if it didn't load.
bool idleLoadPng(const char* path, int maxWidth, int maxHeight, std::vector<uint8_t>& rgba, int& width, int& height);
bool idleDecodePng(const uint8_t* data, size_t size, int maxWidth, int maxHeight, std::vector<uint8_t>& rgba, int& width, int& height);

// The PNG as a cairo surface, null if it didn't load.
cairo_surface_t* idleSurfaceFromPng(const char* path);

// The text broken into at most maxLines lines no wider than width, on spaces where there is one
// and between code points where a word is wider than the line. What doesn't fit ends the last line
// as "...". Empty text gives no lines.
std::vector<std::string> idleWrap(cairo_t* cr, const std::string& text, double width, size_t maxLines);

// The text cut to fit width at the current font with "..." in place of what's cut. Cuts fall on
// code point boundaries, and bytes that aren't UTF-8 come out as U+FFFD. Empty text stays empty.
std::string idleEllipsize(cairo_t* cr, const std::string& text, double width);

} // namespace Present
