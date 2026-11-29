// The system keyboard's language and region, from KEYBOARD_LANGUAGE and KEYBOARD_REGION in env.txt.
// The ids are swkbd's LanguageType and RegionType values. A language is a name (English, French,
// ...) or its id, a region is a name (USA, Europe, ...) or its id, both without regard to case.
// Unset gives English and USA. A language alone picks the first region that takes it, and a pair
// swkbd would turn into English is refused and the default is used. Plain C++ so the Mac can test
// it.

#pragma once

#include <cctype>
#include <cstdlib>
#include <string>

namespace Present {
namespace KeyboardLocale {

struct Language {
    int id;
    const char* name;
    // Regions that take it, as bits of 1 << region id.
    unsigned regions;
};

enum Region { Japan = 0, USA = 1, Europe = 2, China = 3, Korea = 4, Taiwan = 5, RegionCount = 6 };

constexpr unsigned bit(int region) { return 1u << region; }

static const Language languages[] = {
    { 0, "Japanese", bit(Japan) },
    { 1, "English", bit(USA) | bit(Europe) },
    { 2, "French", bit(USA) | bit(Europe) },
    { 3, "German", bit(Europe) },
    { 4, "Italian", bit(Europe) },
    { 5, "Spanish", bit(USA) | bit(Europe) },
    { 6, "SimplifiedChinese", bit(China) },
    { 7, "Korean", bit(Korea) },
    { 8, "Dutch", bit(Europe) },
    { 9, "Portuguese", bit(USA) | bit(Europe) },
    { 10, "Russian", bit(Europe) },
    { 11, "TraditionalChinese", bit(Taiwan) },
};
constexpr int languageCount = sizeof(languages) / sizeof(languages[0]);

static const char* const regionNames[RegionCount] = { "Japan", "USA", "Europe", "China", "Korea", "Taiwan" };

struct Choice {
    int language { 1 };
    int region { USA };
    // Set when a value was refused and the default (or the language's own region) stands.
    bool refused { false };
    std::string note;
};

inline bool sameName(const std::string& a, const char* b)
{
    size_t i = 0;
    for (; i < a.size() && b[i]; ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return i == a.size() && !b[i];
}

// The index in a table of count names, by name or by decimal id. -1 for anything else.
inline int lookup(const std::string& value, const char* const* names, int count)
{
    for (int i = 0; i < count; ++i) {
        if (sameName(value, names[i]))
            return i;
    }
    if (value.empty() || value.size() > 2)
        return -1;
    int number = 0;
    for (char c : value) {
        if (c < '0' || c > '9')
            return -1;
        number = number * 10 + (c - '0');
    }
    return number < count ? number : -1;
}

inline int languageIndex(const std::string& value)
{
    const char* names[languageCount];
    for (int i = 0; i < languageCount; ++i)
        names[i] = languages[i].name;
    return lookup(value, names, languageCount);
}

inline int regionIndex(const std::string& value)
{
    return lookup(value, regionNames, RegionCount);
}

// Either value may be null for unset.
inline Choice choose(const char* languageValue, const char* regionValue)
{
    Choice choice;
    bool haveLanguage = languageValue && *languageValue;
    bool haveRegion = regionValue && *regionValue;
    int language = 1;
    int region = -1;
    if (haveLanguage) {
        language = languageIndex(languageValue);
        if (language < 0) {
            choice.refused = true;
            choice.note = "KEYBOARD_LANGUAGE is not a swkbd language";
            language = 1;
            haveLanguage = false;
        }
    }
    if (haveRegion) {
        region = regionIndex(regionValue);
        if (region < 0) {
            choice.refused = true;
            choice.note = "KEYBOARD_REGION is not a swkbd region";
            haveRegion = false;
        }
    }
    if (!haveRegion) {
        // The first region that takes the language, with USA before Europe.
        region = USA;
        for (int r = 0; r < RegionCount; ++r) {
            if (languages[language].regions & bit(r)) {
                region = r;
                break;
            }
        }
        if (!(languages[language].regions & bit(region)))
            region = USA;
    } else if (!(languages[language].regions & bit(region))) {
        choice.refused = true;
        choice.note = "that language doesn't go with that region, so English and USA";
        language = 1;
        region = USA;
    }
    choice.language = language;
    choice.region = region;
    return choice;
}

inline Choice fromEnvironment()
{
    return choose(std::getenv("KEYBOARD_LANGUAGE"), std::getenv("KEYBOARD_REGION"));
}

inline const char* languageName(int id) { return id >= 0 && id < languageCount ? languages[id].name : "?"; }
inline const char* regionName(int id) { return id >= 0 && id < RegionCount ? regionNames[id] : "?"; }

} // namespace KeyboardLocale
} // namespace Present
