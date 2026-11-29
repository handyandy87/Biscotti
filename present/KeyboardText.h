// What a string has to look like before it goes to swkbd, as UTF-8 in and out. The keys-only
// keyboard reads a line break at the end of its buffer as the Enter key, so a field that already
// holds one answers OK on the first frame and swkbd is told to go before it finished coming up.
// So: control characters never go in, invalid UTF-8 and lone surrogates become U+FFFD, and the text
// is cut to the field's length in UTF-16 units, the way HTML counts maxlength and the keys-only
// buffer holds it, so a character past U+FFFF takes 2. Line breaks inside the text turn into one space each run, the
// ones at either end go, and a tab is a space. Plain C++ so the Mac can test it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace Present {

struct KeyboardTextChanges {
    // Control characters removed or turned into a space.
    unsigned controls { 0 };
    // Bytes that weren't valid UTF-8, or a lone surrogate, put as U+FFFD.
    unsigned invalid { 0 };
    // Characters cut off the end to fit the length.
    unsigned cut { 0 };

    bool any() const { return controls || invalid || cut; }
};

namespace KeyboardTextImpl {

inline void put(std::string& out, char32_t code)
{
    if (code < 0x80)
        out.push_back(static_cast<char>(code));
    else if (code < 0x800) {
        out.push_back(static_cast<char>(0xc0 | (code >> 6)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
    } else if (code < 0x10000) {
        out.push_back(static_cast<char>(0xe0 | (code >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | (code >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
    }
}

// One character off the front of text at index, 0xFFFFFFFF with the bytes it used for the ones
// that aren't valid UTF-8: a stray continuation byte, a cut short or overlong sequence, a surrogate
// or a value past U+10FFFF. An invalid sequence takes one byte, so the next one is looked at on its
// own.
inline char32_t next(const std::string& text, size_t& index)
{
    auto byte = static_cast<unsigned char>(text[index]);
    if (byte < 0x80) {
        ++index;
        return byte;
    }
    int extra = byte >= 0xf0 && byte < 0xf5 ? 3 : byte >= 0xe0 && byte < 0xf0 ? 2 : byte >= 0xc2 && byte < 0xe0 ? 1 : -1;
    if (extra < 0 || index + extra >= text.size()) {
        ++index;
        return 0xffffffff;
    }
    char32_t code = byte & (0x3f >> extra);
    for (int more = 1; more <= extra; ++more) {
        auto follow = static_cast<unsigned char>(text[index + more]);
        if ((follow & 0xc0) != 0x80) {
            ++index;
            return 0xffffffff;
        }
        code = (code << 6) | (follow & 0x3f);
    }
    bool overlong = (extra == 2 && code < 0x800) || (extra == 3 && code < 0x10000);
    if (overlong || (code >= 0xd800 && code < 0xe000) || code > 0x10ffff) {
        ++index;
        return 0xffffffff;
    }
    index += extra + 1;
    return code;
}

inline bool lineBreak(char32_t code)
{
    return code == '\n' || code == '\r' || code == 0x0b || code == 0x0c || code == 0x85 || code == 0x2028 || code == 0x2029;
}

inline bool control(char32_t code)
{
    return code < 0x20 || (code >= 0x7f && code < 0xa0);
}

} // namespace KeyboardTextImpl

// A field's length limit as swkbd's input form and keys take it: -1 for none, which is what a
// limit under 1 means too, since 0 would leave a field nothing to take.
inline int swkbdMaxLength(int maxLength) { return maxLength > 0 ? maxLength : -1; }

// maxLength is in UTF-16 units, and anything under 1 is no limit, as the keyboard takes it. changes
// says what was done, for the log.
inline std::string keyboardText(const std::string& text, int maxLength, KeyboardTextChanges* changes = nullptr)
{
    using namespace KeyboardTextImpl;
    KeyboardTextChanges seen;
    std::string out;
    // Characters in out, and a line break waiting to become a space once something follows it.
    size_t units = 0;
    bool pendingSpace = false;
    bool atStart = true;
    for (size_t index = 0; index < text.size();) {
        char32_t code = next(text, index);
        if (code == 0xffffffff) {
            ++seen.invalid;
            code = 0xfffd;
        } else if (lineBreak(code)) {
            ++seen.controls;
            if (!atStart)
                pendingSpace = true;
            continue;
        } else if (code == '\t') {
            ++seen.controls;
            code = ' ';
        } else if (control(code)) {
            ++seen.controls;
            continue;
        }
        size_t codeUnits = code > 0xffff ? 2 : 1;
        size_t room = (pendingSpace ? 1 : 0) + codeUnits;
        if (maxLength > 0 && units + room > static_cast<size_t>(maxLength)) {
            ++seen.cut;
            continue;
        }
        if (pendingSpace) {
            out.push_back(' ');
            ++units;
            pendingSpace = false;
        }
        atStart = false;
        put(out, code);
        units += codeUnits;
    }
    if (changes)
        *changes = seen;
    return out;
}

} // namespace Present
