// Mac checks for EmojiBlankWiiU.h against the host ICU and its data, which holds the emoji
// properties (uemoji.icu). A stand-in font covers Latin, CJK and a few symbols, and widths follow
// the engine's text paths: a default-ignorable character no font has is dropped, a covered
// character takes one unit, and any other missing character takes one unit for its box unless
// blankWhenMissing drops it.

#include "EmojiBlankWiiU.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <unicode/udata.h>
#include <unicode/utf8.h>

using namespace WebCore;

static int failures = 0;

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

static bool covered(UChar32 character)
{
    if (character >= 0x20 && character < 0x250)
        return true;
    if (character >= 0x4E00 && character <= 0x9FFF)
        return true;
    switch (character) {
    case 0x2022: // bullet
    case 0x2122: // trademark
    case 0x2190: // left arrow
    case 0x2192: // right arrow
    case 0x2660: // spade
    case 0x2663: // club
    case 0x2665: // heart suit
    case 0x266A: // eighth note
    case 0x2764: // heavy black heart
        return true;
    }
    return false;
}

static int width(const std::string& text, bool blank)
{
    int total = 0;
    int32_t index = 0;
    int32_t length = static_cast<int32_t>(text.size());
    while (index < length) {
        UChar32 character;
        U8_NEXT(text.data(), index, length, character);
        if (covered(character))
            ++total;
        else if (u_hasBinaryProperty(character, UCHAR_DEFAULT_IGNORABLE_CODE_POINT))
            continue;
        else if (!(blank ? EmojiBlank::blankWhenMissing(character) : false))
            ++total;
    }
    return total;
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: emoji-blank-test icudt70l.dat\n");
        return 2;
    }
    FILE* file = fopen(argv[1], "rb");
    if (!file) {
        perror(argv[1]);
        return 2;
    }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    void* data = malloc(size);
    if (fread(data, 1, size, file) != static_cast<size_t>(size))
        return 2;
    fclose(file);
    UErrorCode error = U_ZERO_ERROR;
    udata_setCommonData(data, &error);
    if (U_FAILURE(error))
        return 2;

    CHECK(EmojiBlank::switchOn(nullptr));
    CHECK(EmojiBlank::switchOn("1"));
    CHECK(!EmojiBlank::switchOn("0"));
    CHECK(EmojiBlank::enabled());

    // Emoji alone and among text take no width.
    CHECK(width("\U0001F600", true) == 0);
    CHECK(width("Hi \U0001F600!", true) == width("Hi !", true));
    CHECK(width("Hi \U0001F600!", false) == width("Hi !", false) + 1);
    CHECK(width("\U0001F525\U0001F3B5\u231A\u2B50", true) == 0);

    // Accents, CJK and covered symbols are the same with it on or off.
    std::string text = "caf\u00E9 \u00F1 \u6F22\u5B57 \u00A9\u2122\u2192\u2660\u266A\u2022";
    CHECK(width(text, true) == 16);
    CHECK(width(text, false) == 16);

    // A skin tone modifier, a family joined by U+200D and a flag take no width as a whole.
    CHECK(width("\U0001F44D\U0001F3FD", true) == 0);
    CHECK(width("\U0001F44D\U0001F3FD", false) == 2);
    CHECK(width("\U0001F468\u200D\U0001F469\u200D\U0001F467", true) == 0);
    CHECK(width("\U0001F1FA\U0001F1F8", true) == 0);
    // A subdivision flag's tag characters, and stray selectors and joiners.
    CHECK(width("\U0001F3F4\U000E0067\U000E0062\U000E0065\U000E006E\U000E0067\U000E007F", true) == 0);
    CHECK(width("a\uFE0F\uFE0E\u200Db", true) == 2);

    // A covered character keeps drawing with U+FE0F after it, and a keycap keeps its digit.
    CHECK(width("\u2764\uFE0F", true) == 1);
    CHECK(width("1\uFE0F\u20E3", true) == 1);

    // Emoji only matter where they're missing; a missing character that isn't emoji keeps its box.
    CHECK(EmojiBlank::isEmoji(0x00A9));
    CHECK(EmojiBlank::isEmoji(0x1F3FB));
    CHECK(EmojiBlank::isEmoji(0x1F1E6));
    CHECK(EmojiBlank::isEmoji(0x20E3));
    CHECK(!EmojiBlank::isEmoji('A'));
    CHECK(!EmojiBlank::isEmoji(0x0E01));
    CHECK(!EmojiBlank::isEmoji(0xFE0F));
    CHECK(width("\u0E01", true) == 1);

    if (failures)
        fprintf(stderr, "emoji-blank-test: %d failed\n", failures);
    else
        printf("emoji-blank-test: all passed\n");
    return failures ? 1 : 0;
}
