// Emoji that no font has a glyph for draw nothing and take no width, in place of the font's
// missing-glyph box. The text paths call blankWhenMissing only for a character that came out as
// glyph 0, so a font that has the character still draws it. WEBKIT_EMOJI_BLANK=0 turns it off.
// The joiners, variation selectors and tag characters around emoji are default ignorable, and
// WebKit already drops those when no font has them.
// Plain C++ on ICU, so the Mac test runs it against the host ICU. ICU reads the emoji properties
// from uemoji.icu in its data, which the engine has loaded before any text draws.

#pragma once

#include <cstdlib>
#include <cstring>
#include <unicode/uchar.h>

namespace WebCore::EmojiBlank {

constexpr UChar32 combiningEnclosingKeycap = 0x20E3;

// Pictographs and emoji-presentation characters, which take in the regional indicators of flags
// and the skin tone modifiers, plus the keycap mark. Copyright, trademark, arrows and card suits
// are pictographs too, and only blank where no font has them.
inline bool isEmoji(UChar32 character)
{
    return character == combiningEnclosingKeycap
        || u_hasBinaryProperty(character, UCHAR_EMOJI_PRESENTATION)
        || u_hasBinaryProperty(character, UCHAR_EXTENDED_PICTOGRAPHIC);
}

// On unless the value is "0".
inline bool switchOn(const char* value)
{
    return !value || strcmp(value, "0");
}

// Read once, the first time a missing emoji turns up, which is after the app has read env.txt.
inline bool enabled()
{
    static const bool on = switchOn(getenv("WEBKIT_EMOJI_BLANK"));
    return on;
}

// Whether a character no font has a glyph for gets dropped instead of drawn as the box.
inline bool blankWhenMissing(UChar32 character)
{
    return isEmoji(character) && enabled();
}

} // namespace WebCore::EmojiBlank
