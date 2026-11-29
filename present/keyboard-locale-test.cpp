// Mac checks for the keyboard's language and region from env.txt.
//   keyboard-locale-test

#include "KeyboardLocale.h"

#include <cstdio>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

using namespace Present::KeyboardLocale;

bool is(const Choice& c, int language, int region, bool refused)
{
    return c.language == language && c.region == region && c.refused == refused;
}

}

int main()
{
    check(languageCount == 12, "twelve languages, ids 0 to 11");
    for (int i = 0; i < languageCount; ++i) {
        if (languages[i].id != i || !languages[i].regions) {
            check(false, "table ids run in order and every language has a region");
            break;
        }
    }
    check(is(choose(nullptr, nullptr), 1, USA, false), "unset is English and USA");
    check(is(choose("", ""), 1, USA, false), "empty is English and USA");
    check(is(choose("French", nullptr), 2, USA, false), "French alone gets USA");
    check(is(choose("german", nullptr), 3, Europe, false), "German alone gets Europe, any case");
    check(is(choose("Japanese", nullptr), 0, Japan, false), "Japanese alone gets Japan");
    check(is(choose("TraditionalChinese", nullptr), 11, Taiwan, false), "Traditional Chinese gets Taiwan");
    check(is(choose("7", nullptr), 7, Korea, false), "language by id");
    check(is(choose("Spanish", "Europe"), 5, Europe, false), "Spanish for Europe");
    check(is(choose("Portuguese", "usa"), 9, USA, false), "Portuguese for USA");
    check(is(choose(nullptr, "Europe"), 1, Europe, false), "region alone keeps English");
    check(is(choose("English", "4"), 1, USA, true), "English for Korea is refused");
    check(is(choose("German", "USA"), 1, USA, true), "German for USA is refused");
    check(is(choose("Klingon", nullptr), 1, USA, true), "unknown language is refused");
    check(is(choose("12", nullptr), 1, USA, true), "id 12 (Invalid) is refused");
    check(is(choose("-1", nullptr), 1, USA, true), "negative id is refused");
    check(is(choose("123", nullptr), 1, USA, true), "long id is refused");
    check(is(choose(nullptr, "Mars"), 1, USA, true), "unknown region is refused");
    check(is(choose("French", "Mars"), 2, USA, true), "bad region keeps a good language");
    check(!choose("Klingon", nullptr).note.empty(), "a refusal has a note");
    check(regionIndex("Taiwan") == 5 && regionIndex("6") == -1, "region table ends at Taiwan");

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
