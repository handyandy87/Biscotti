/*
 * Subtitles and captions over a video's picture: a WebVTT cue's text read into lines of styled runs,
 * and the cues showing now laid out over a picture of a given size the way WebVTT's rules place
 * them. WebCore parses the files and keeps the active cues; this takes them from
 * Biscotti::MediaElement::cues. Like MediaControls.h it draws nothing, and it measures text through
 * the app's function, so the same layout runs on the console and on the Mac.
 *
 * Everything is in the picture's pixels, x right and y down from its top left corner.
 *
 * Internal.
 */

#pragma once

#include "BiscottiBrowsing.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Present {
namespace Captions {

// The look: white text on a box of 80% black, in the font the console's language reads in.
constexpr uint32_t kTextColor = 0xffffff;
constexpr uint32_t kBoxColor = 0x000000;
constexpr double kBoxAlpha = 0.8;
// 5% of the picture's height, and never under the minimum the app gives for the screen.
constexpr double kFontShare = 0.05;
constexpr double kLineHeight = 1.2;
// The box reaches this far past the text at each end of a line, in font sizes.
constexpr double kBoxPad = 0.25;
// No line is wider than this share of the picture.
constexpr double kMaxWidth = 0.8;
// The safe area: nothing goes nearer the picture's edge than this share of each side.
constexpr double kSafeMargin = 0.05;

struct Style {
    bool bold { false };
    bool italic { false };
    bool underline { false };
    uint32_t color { kTextColor };
    // A bg_ class's color in place of the cue box's.
    bool background { false };
    uint32_t backgroundColor { kBoxColor };

    bool operator==(const Style&) const = default;
};

struct Run {
    std::string text;
    Style style;

    bool operator==(const Run&) const = default;
};

// One line of a cue's text, as its line breaks split it.
using Line = std::vector<Run>;

// WebVTT's default text colors, the classes ::cue(.name) and ::cue(.bg_name) give.
inline bool classColor(const std::string& name, uint32_t& color)
{
    struct Named {
        const char* name;
        uint32_t color;
    };
    static constexpr Named colors[] = {
        { "white", 0xffffff }, { "lime", 0x00ff00 }, { "cyan", 0x00ffff }, { "red", 0xff0000 },
        { "yellow", 0xffff00 }, { "magenta", 0xff00ff }, { "blue", 0x0000ff }, { "black", 0x000000 },
    };
    for (auto& named : colors) {
        if (name == named.name) {
            color = named.color;
            return true;
        }
    }
    return false;
}

inline void appendUtf8(std::string& out, uint32_t code)
{
    if (code < 0x80)
        out += static_cast<char>(code);
    else if (code < 0x800) {
        out += static_cast<char>(0xc0 | code >> 6);
        out += static_cast<char>(0x80 | (code & 0x3f));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xe0 | code >> 12);
        out += static_cast<char>(0x80 | (code >> 6 & 0x3f));
        out += static_cast<char>(0x80 | (code & 0x3f));
    } else if (code < 0x110000) {
        out += static_cast<char>(0xf0 | code >> 18);
        out += static_cast<char>(0x80 | (code >> 12 & 0x3f));
        out += static_cast<char>(0x80 | (code >> 6 & 0x3f));
        out += static_cast<char>(0x80 | (code & 0x3f));
    }
}

// A character reference at text[at], '&' included. Hands back how many bytes it took, 0 when it
// isn't one this knows, so the '&' stays as it is. The ';' is looked for only in the 10 bytes after
// the '&', so a cue of '&'s reads in one pass.
inline size_t readReference(const std::string& text, size_t at, std::string& out)
{
    size_t limit = std::min(text.size(), at + 11);
    size_t end = at;
    while (end < limit && text[end] != ';')
        ++end;
    if (end == limit)
        return 0;
    std::string name = text.substr(at + 1, end - at - 1);
    struct Named {
        const char* name;
        uint32_t code;
    };
    static constexpr Named names[] = {
        { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' },
        { "nbsp", 0xa0 }, { "lrm", 0x200e }, { "rlm", 0x200f },
    };
    for (auto& named : names) {
        if (name == named.name) {
            appendUtf8(out, named.code);
            return end - at + 1;
        }
    }
    if (name.size() > 1 && name[0] == '#') {
        bool hex = name[1] == 'x' || name[1] == 'X';
        std::string digits = name.substr(hex ? 2 : 1);
        if (digits.empty() || digits.find_first_not_of(hex ? "0123456789abcdefABCDEF" : "0123456789") != std::string::npos)
            return 0;
        uint32_t code = static_cast<uint32_t>(std::stoul(digits, nullptr, hex ? 16 : 10));
        if (!code || code > 0x10ffff)
            return 0;
        appendUtf8(out, code);
        return end - at + 1;
    }
    return 0;
}

// A cue's text as lines of runs. <b>, <i> and <u> style what they hold, <c> takes the color
// classes, <v> and <lang> keep their text and drop the rest, <ruby> keeps its base text and drops
// <rt>, and timestamp tags and tags it doesn't know go. A tag left open ends with the cue.
inline std::vector<Line> parseCueText(const std::string& text)
{
    struct Open {
        std::string name;
        Style style;
    };
    std::vector<Open> open;
    Style style;
    int inRt = 0;
    std::vector<Line> lines(1);
    std::string pending;
    auto flush = [&] {
        if (pending.empty())
            return;
        auto& line = lines.back();
        if (!line.empty() && line.back().style == style)
            line.back().text += pending;
        else
            line.push_back({ pending, style });
        pending.clear();
    };
    for (size_t at = 0; at < text.size();) {
        char c = text[at];
        if (c == '\r' || c == '\n') {
            flush();
            lines.emplace_back();
            at += c == '\r' && at + 1 < text.size() && text[at + 1] == '\n' ? 2 : 1;
            continue;
        }
        if (c == '&') {
            std::string decoded;
            if (size_t used = readReference(text, at, decoded)) {
                if (!inRt)
                    pending += decoded;
                at += used;
                continue;
            }
        }
        if (c != '<') {
            if (!inRt)
                pending += c;
            ++at;
            continue;
        }
        size_t end = text.find('>', at);
        if (end == std::string::npos)
            break;
        std::string tag = text.substr(at + 1, end - at - 1);
        at = end + 1;
        if (tag.empty() || std::isdigit(static_cast<unsigned char>(tag[0])))
            continue;
        if (tag[0] == '/') {
            std::string name = tag.substr(1);
            auto found = std::find_if(open.rbegin(), open.rend(), [&](const Open& o) { return o.name == name; });
            if (found == open.rend())
                continue;
            flush();
            size_t keep = open.rend() - found - 1;
            for (size_t index = keep; index < open.size(); ++index)
                inRt -= open[index].name == "rt";
            style = open[keep].style;
            open.resize(keep);
            continue;
        }
        size_t nameEnd = tag.find_first_of(". \t");
        std::string name = tag.substr(0, nameEnd);
        if (name != "b" && name != "i" && name != "u" && name != "c" && name != "v" && name != "lang" && name != "ruby" && name != "rt")
            continue;
        flush();
        open.push_back({ name, style });
        if (name == "b")
            style.bold = true;
        else if (name == "i")
            style.italic = true;
        else if (name == "u")
            style.underline = true;
        else if (name == "rt")
            ++inRt;
        // Classes go on any tag but rt, up to the first space.
        std::string classes = nameEnd == std::string::npos || tag[nameEnd] != '.' ? "" : tag.substr(nameEnd + 1, tag.find_first_of(" \t", nameEnd) - nameEnd - 1);
        for (size_t start = 0; start <= classes.size() && !classes.empty();) {
            size_t dot = classes.find('.', start);
            std::string one = classes.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
            uint32_t color;
            if (one.rfind("bg_", 0) == 0 && classColor(one.substr(3), color)) {
                style.background = true;
                style.backgroundColor = color;
            } else if (classColor(one, color))
                style.color = color;
            if (dot == std::string::npos)
                break;
            start = dot + 1;
        }
    }
    flush();
    return lines;
}

// The width of a run's text at a font size, in pixels, from the app's font.
using Measure = std::function<double(const std::string& text, const Style&, double fontSize)>;

// One line on the picture: its runs, where its text starts and its box.
struct PlacedLine {
    Line runs;
    double x { 0 };
    double y { 0 };
    double width { 0 };
    double height { 0 };
    // The box behind it, the text plus kBoxPad at each end.
    double boxX { 0 };
    double boxWidth { 0 };
};

struct Layout {
    double fontSize { 0 };
    std::vector<PlacedLine> lines;
};

// The bytes of the UTF-8 character at text[at].
inline size_t charLength(const std::string& text, size_t at)
{
    unsigned char c = text[at];
    size_t length = c < 0x80 ? 1 : c >> 5 == 6 ? 2 : c >> 4 == 14 ? 3 : c >> 3 == 30 ? 4 : 1;
    return std::min(length, text.size() - at);
}

inline uint32_t codeAt(const std::string& text, size_t at)
{
    size_t length = charLength(text, at);
    unsigned char c = text[at];
    uint32_t code = length == 1 ? c : length == 2 ? c & 0x1f : length == 3 ? c & 0x0f : c & 0x07;
    for (size_t index = 1; index < length; ++index)
        code = code << 6 | (static_cast<unsigned char>(text[at + index]) & 0x3f);
    return code;
}

// Kana, CJK, Hangul and full-width forms break between any two characters.
inline bool breaksAnywhere(uint32_t code)
{
    return (code >= 0x2e80 && code <= 0x9fff) || (code >= 0xac00 && code <= 0xd7af) || (code >= 0xf900 && code <= 0xfaff)
        || (code >= 0xff00 && code <= 0xffef) || (code >= 0x20000 && code <= 0x2fa1f);
}

// A line's text cut into pieces a line can break after: each word with the spaces after it, and
// each character of the scripts that break anywhere.
struct Piece {
    std::string text;
    Style style;
    // Only spaces, which a line drops at its end.
    bool space { false };
    bool breakAfter { false };
};

inline std::vector<Piece> piecesOf(const Line& line)
{
    std::vector<Piece> pieces;
    for (auto& run : line) {
        for (size_t at = 0; at < run.text.size();) {
            size_t length = charLength(run.text, at);
            uint32_t code = codeAt(run.text, at);
            bool space = code == ' ' || code == '\t' || code == 0x3000;
            bool anywhere = breaksAnywhere(code);
            // A line can break before one of those characters as well as after it.
            if (anywhere && !pieces.empty())
                pieces.back().breakAfter = true;
            if (pieces.empty() || pieces.back().breakAfter || !(pieces.back().style == run.style) || pieces.back().space != space || anywhere)
                pieces.push_back({ "", run.style, space, false });
            pieces.back().text.append(run.text, at, length);
            if (space || anywhere)
                pieces.back().breakAfter = true;
            at += length;
        }
        // A run ends without a break of its own: the next run's first piece goes on with it.
    }
    return pieces;
}

// Lines no wider than maxWidth, broken at the pieces' break points, and a piece wider than a whole
// line on a line of its own.
inline std::vector<std::pair<Line, double>> wrap(const Line& line, double maxWidth, double fontSize, const Measure& measure)
{
    std::vector<std::pair<Line, double>> out;
    auto pieces = piecesOf(line);
    Line current;
    double width = 0;
    // Pieces since the last break point, which move to the next line together.
    std::vector<Piece> word;
    double wordWidth = 0;
    auto add = [](Line& to, const Piece& piece) {
        if (!to.empty() && to.back().style == piece.style)
            to.back().text += piece.text;
        else
            to.push_back({ piece.text, piece.style });
    };
    auto trimmed = [&](Line l, double w) {
        // Spaces at the end of a line take no room.
        while (!l.empty()) {
            auto& text = l.back().text;
            size_t keep = text.find_last_not_of(" \t");
            if (keep == text.size() - 1)
                break;
            std::string tail = text.substr(keep == std::string::npos ? 0 : keep + 1);
            w -= measure(tail, l.back().style, fontSize);
            if (keep == std::string::npos)
                l.pop_back();
            else {
                text.erase(keep + 1);
                break;
            }
        }
        return std::make_pair(l, std::max(0.0, w));
    };
    auto endWord = [&] {
        if (word.empty())
            return;
        if (!current.empty() && width + wordWidth > maxWidth) {
            out.push_back(trimmed(current, width));
            current.clear();
            width = 0;
            // A new line doesn't start with the spaces that ended the last.
            while (!word.empty() && word.front().space) {
                wordWidth -= measure(word.front().text, word.front().style, fontSize);
                word.erase(word.begin());
            }
        }
        for (auto& piece : word)
            add(current, piece);
        width += wordWidth;
        word.clear();
        wordWidth = 0;
    };
    for (auto& piece : pieces) {
        word.push_back(piece);
        wordWidth += measure(piece.text, piece.style, fontSize);
        if (piece.breakAfter)
            endWord();
    }
    endWord();
    if (!current.empty())
        out.push_back(trimmed(current, width));
    if (out.empty())
        out.push_back({ { }, 0 });
    return out;
}

inline double fontSizeFor(double pictureHeight, double minimum)
{
    return std::max(minimum, std::round(pictureHeight * kFontShare));
}

// The cues over a width by height picture. Each cue is at most as many lines as the safe area is
// tall, each no wider than its size and kMaxWidth's share of the picture, lined up by its align, at its position and line, and
// kept inside the safe area. Cues on auto lines stack up from the bottom in the order they started,
// and a cue on a line another took moves away from it, up for lines counted from the bottom and down
// for lines from the top. Vertical cues lay out across.
inline Layout layOut(const std::vector<Biscotti::MediaCue>& cues, double width, double height, double minFontSize, const Measure& measure)
{
    Layout layout;
    if (width <= 0 || height <= 0)
        return layout;
    double fontSize = fontSizeFor(height, minFontSize);
    layout.fontSize = fontSize;
    double lineHeight = std::round(fontSize * kLineHeight);
    double pad = fontSize * kBoxPad;
    double safeLeft = width * kSafeMargin;
    double safeRight = width - safeLeft;
    double safeTop = height * kSafeMargin;
    double safeBottom = height - safeTop;
    int maxLines = std::max(1, static_cast<int>((safeBottom - safeTop) / lineHeight));
    // The blocks placed so far, top and bottom, for the cues after them to keep clear of.
    std::vector<std::pair<double, double>> taken;
    auto overlaps = [&](double top, double bottom) {
        for (auto& block : taken) {
            if (top < block.second && bottom > block.first)
                return true;
        }
        return false;
    };

    for (auto& cue : cues) {
        auto parsed = parseCueText(cue.text);
        // Where the cue's box goes across, in percent, from its position and align.
        bool left = cue.align == 0 || cue.align == 3;
        bool right = cue.align == 2 || cue.align == 4;
        double position = std::isnan(cue.position) ? (left ? 0 : right ? 100 : 50) : cue.position;
        int positionAlign = cue.positionAlign != 3 ? cue.positionAlign : left ? 0 : right ? 2 : 1;
        double maximum = positionAlign == 0 ? 100 - position : positionAlign == 2 ? position : 2 * std::min(position, 100 - position);
        double size = std::clamp(std::min(cue.size, maximum), 0.0, kMaxWidth * 100);
        if (size <= 0)
            size = kMaxWidth * 100;
        double boxLeft = positionAlign == 0 ? position : positionAlign == 2 ? position - size : position - size / 2;
        double boxWidth = width * size / 100;
        double boxX = width * boxLeft / 100;
        // Inside the safe area, and no wider than it.
        boxWidth = std::min(boxWidth, safeRight - safeLeft);
        boxX = std::clamp(boxX, safeLeft, safeRight - boxWidth);

        std::vector<std::pair<Line, double>> lines;
        for (auto& line : parsed) {
            for (auto& wrapped : wrap(line, std::max(1.0, boxWidth - 2 * pad), fontSize, measure)) {
                if (static_cast<int>(lines.size()) < maxLines)
                    lines.push_back(std::move(wrapped));
            }
        }
        // A cue with nothing in it takes no room.
        bool empty = std::all_of(lines.begin(), lines.end(), [](auto& line) { return line.first.empty(); });
        if (empty)
            continue;
        double blockHeight = lines.size() * lineHeight;

        // Where it goes down, and which way it moves off a line another cue has.
        double top;
        double step;
        if (!cue.snapToLines && !std::isnan(cue.line)) {
            double at = height * cue.line / 100;
            top = cue.lineAlign == 0 ? at : cue.lineAlign == 1 ? at - blockHeight / 2 : at - blockHeight;
            step = 0;
        } else if (!std::isnan(cue.line) && cue.line >= 0) {
            top = safeTop + cue.line * lineHeight;
            step = lineHeight;
        } else {
            // Auto is the last line, -1.
            double line = std::isnan(cue.line) ? -1 : cue.line;
            top = safeBottom + (line + 1) * lineHeight - blockHeight;
            step = -lineHeight;
        }
        top = std::clamp(top, safeTop, std::max(safeTop, safeBottom - blockHeight));
        if (step) {
            for (int tries = 0; overlaps(top, top + blockHeight) && tries < 32; ++tries) {
                double next = top + step;
                if (next < safeTop || next + blockHeight > safeBottom)
                    break;
                top = next;
            }
        }
        taken.push_back({ top, top + blockHeight });

        for (size_t index = 0; index < lines.size(); ++index) {
            auto& [runs, textWidth] = lines[index];
            PlacedLine placed;
            placed.runs = runs;
            placed.width = textWidth;
            placed.height = lineHeight;
            placed.y = top + index * lineHeight;
            double room = boxWidth - 2 * pad;
            double offset = left ? 0 : right ? room - textWidth : (room - textWidth) / 2;
            placed.x = boxX + pad + std::max(0.0, offset);
            placed.boxX = placed.x - pad;
            placed.boxWidth = textWidth + 2 * pad;
            if (!runs.empty())
                layout.lines.push_back(std::move(placed));
        }
    }
    return layout;
}

// The area every line's box covers, for the app to draw into one picture. Empty with no lines.
struct Bounds {
    double x { 0 };
    double y { 0 };
    double width { 0 };
    double height { 0 };
};

// Where a videoWidth by videoHeight picture shows on a screen in the full-screen player: fitted
// and centered, zoom times bigger, and cut to the screen. The whole screen while the size isn't
// known.
inline Bounds fitPicture(int videoWidth, int videoHeight, double screenWidth, double screenHeight, double zoom)
{
    if (videoWidth <= 0 || videoHeight <= 0)
        return { 0, 0, screenWidth, screenHeight };
    double fit = std::min(screenWidth / videoWidth, screenHeight / videoHeight) * zoom;
    double width = videoWidth * fit;
    double height = videoHeight * fit;
    double x = (screenWidth - width) / 2;
    double y = (screenHeight - height) / 2;
    double left = std::max(0.0, x), top = std::max(0.0, y);
    return { left, top, std::min(screenWidth, x + width) - left, std::min(screenHeight, y + height) - top };
}

// How far to lift the cues so the bottom of what they cover, at bottom in the picture's pixels,
// clears something over the picture from cover down.
inline double liftFor(double bottom, double cover)
{
    return std::max(0.0, bottom - cover);
}

inline Bounds boundsOf(const Layout& layout)
{
    if (layout.lines.empty())
        return { };
    double left = layout.lines[0].boxX, top = layout.lines[0].y;
    double right = left + layout.lines[0].boxWidth, bottom = top + layout.lines[0].height;
    for (auto& line : layout.lines) {
        left = std::min(left, line.boxX);
        top = std::min(top, line.y);
        right = std::max(right, line.boxX + line.boxWidth);
        bottom = std::max(bottom, line.y + line.height);
    }
    return { left, top, right - left, bottom - top };
}

} // namespace Captions
} // namespace Present
