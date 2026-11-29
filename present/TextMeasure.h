// Text widths for the 2D screens: one scratch cairo surface per thread and a memo of
// (font, size, text) to advance, capped at kCap entries and cleared when it fills. advance(cr, text)
// measures in cr's current font and gives the same number cairo_text_extents does; the memo only
// skips the repeat. Text that isn't well-formed UTF-8 measures 0 without going to cairo, which would
// leave the context in an error state that zeroes every measure after it. A font that isn't a toy face (select_font_face) is measured every time.
// TEXT_MEASURE_CACHE=0 turns the memo off, and the first call logs which way it is.
//
// Internal.

#pragma once

#include <cairo.h>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

namespace TextMeasure {

constexpr size_t kCap = 8192;

struct Stats {
    size_t surfaces = 0;
    size_t hits = 0;
    size_t misses = 0;
};

struct State {
    cairo_surface_t* surface = nullptr;
    cairo_t* cr = nullptr;
    std::unordered_map<std::string, double> memo;
    Stats stats;
    bool memoOn = true;
    bool logged = false;
};

#ifdef __WIIU__
// The console's link has no thread_local (elf2rpl refuses its relocations), so each thread's state
// sits in a table keyed by thread id. Map nodes don't move, so a thread keeps its reference.
inline State& state()
{
    static std::mutex lock;
    static std::map<std::thread::id, State> table;
    std::lock_guard<std::mutex> hold(lock);
    return table[std::this_thread::get_id()];
}
#else
inline State& state()
{
    thread_local State s;
    return s;
}
#endif

inline Stats stats() { return state().stats; }

// Forgets the memo and the counters; the scratch surface stays.
inline void reset()
{
    State& s = state();
    s.memo.clear();
    s.stats = Stats { s.stats.surfaces, 0, 0 };
}

inline void begin(State& s)
{
    if (s.logged)
        return;
    s.logged = true;
    const char* set = std::getenv("TEXT_MEASURE_CACHE");
    s.memoOn = !(set && set[0] == '0' && !set[1]);
    std::fprintf(stderr, "text measure: memo %s, cap %zu\n", s.memoOn ? "on" : "off", kCap);
}

// The context every measure without a drawing context uses, made again if cairo put it in error.
inline cairo_t* scratch()
{
    State& s = state();
    if (s.cr && cairo_status(s.cr) != CAIRO_STATUS_SUCCESS) {
        cairo_destroy(s.cr);
        cairo_surface_destroy(s.surface);
        s.cr = nullptr;
        s.surface = nullptr;
    }
    if (!s.cr) {
        s.surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
        s.cr = cairo_create(s.surface);
        ++s.stats.surfaces;
    }
    return s.cr;
}

// Whether text is UTF-8 cairo takes: no overlong forms, surrogates, noncharacters or code points
// past U+10FFFF.
inline bool wellFormed(const std::string& text)
{
    const auto* at = reinterpret_cast<const unsigned char*>(text.data());
    const auto* end = at + text.size();
    while (at < end) {
        unsigned char lead = *at;
        size_t length;
        unsigned point;
        if (lead < 0x80) {
            ++at;
            continue;
        } else if (lead >= 0xc2 && lead <= 0xdf) {
            length = 2;
            point = lead & 0x1f;
        } else if (lead >= 0xe0 && lead <= 0xef) {
            length = 3;
            point = lead & 0x0f;
        } else if (lead >= 0xf0 && lead <= 0xf4) {
            length = 4;
            point = lead & 0x07;
        } else {
            return false;
        }
        if (static_cast<size_t>(end - at) < length)
            return false;
        for (size_t i = 1; i < length; ++i) {
            if ((at[i] & 0xc0) != 0x80)
                return false;
            point = point << 6 | (at[i] & 0x3f);
        }
        if ((length == 3 && point < 0x800) || (length == 4 && point < 0x10000) || point > 0x10ffff
            || (point >= 0xd800 && point <= 0xdfff))
            return false;
        at += length;
    }
    return true;
}

inline double extentsAdvance(cairo_t* cr, const std::string& text)
{
    if (!wellFormed(text))
        return 0;
    cairo_text_extents_t extents;
    cairo_text_extents(cr, text.c_str(), &extents);
    return extents.x_advance;
}

// How far text advances in cr's current font.
inline double advance(cairo_t* cr, const std::string& text)
{
    State& s = state();
    begin(s);
    cairo_font_face_t* face = cairo_get_font_face(cr);
    if (!s.memoOn || !face || cairo_font_face_get_type(face) != CAIRO_FONT_TYPE_TOY)
        return extentsAdvance(cr, text);

    cairo_matrix_t font;
    cairo_matrix_t ctm;
    cairo_get_font_matrix(cr, &font);
    cairo_get_matrix(cr, &ctm);
    double numbers[] = { font.xx, font.xy, font.yx, font.yy, ctm.xx, ctm.xy, ctm.yx, ctm.yy };
    int style[] = { cairo_toy_font_face_get_slant(face), cairo_toy_font_face_get_weight(face) };
    const char* family = cairo_toy_font_face_get_family(face);

    std::string key;
    key.reserve(sizeof(numbers) + sizeof(style) + 64 + text.size());
    key.append(reinterpret_cast<const char*>(numbers), sizeof(numbers));
    key.append(reinterpret_cast<const char*>(style), sizeof(style));
    key.append(family ? family : "");
    key.push_back('\0');
    key.append(text);

    auto found = s.memo.find(key);
    if (found != s.memo.end()) {
        ++s.stats.hits;
        return found->second;
    }
    ++s.stats.misses;
    double width = extentsAdvance(cr, text);
    if (cairo_status(cr) != CAIRO_STATUS_SUCCESS)
        return width;
    if (s.memo.size() >= kCap)
        s.memo.clear();
    s.memo.emplace(std::move(key), width);
    return width;
}

// How far text advances in a toy font at size, on the scratch context.
inline double advance(const char* family, cairo_font_slant_t slant, cairo_font_weight_t weight, double size, const std::string& text)
{
    cairo_t* cr = scratch();
    cairo_select_font_face(cr, family, slant, weight);
    cairo_set_font_size(cr, size);
    return advance(cr, text);
}

}
