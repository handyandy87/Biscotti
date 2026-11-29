// Mac checks for the engine's default language: C and POSIX with or without a codeset or modifier,
// an empty or missing locale, and real locales turned into tags. With a path to PlatformWiiU.cmake,
// also that WTF builds LanguageWiiU.cpp and not LanguageUnix.cpp.
//   locale-language-test [port/Source/WTF/wtf/PlatformWiiU.cmake]

#include "LocaleLanguage.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace {

int failures = 0;

void expect(const char* locale, const char* tag)
{
    std::string got = Biscotti::languageFromLocale(locale);
    bool ok = got == tag;
    printf("%s %-14s -> %s", ok ? "  ok  " : "  FAIL", locale ? locale : "(null)", got.c_str());
    if (!ok)
        printf(", want %s", tag);
    printf("\n");
    if (!ok)
        ++failures;
}

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

} // namespace

int main(int argc, char** argv)
{
    expect("C", "en-US");
    expect("POSIX", "en-US");
    expect("C.UTF-8", "en-US");
    expect("C.utf8", "en-US");
    expect("c.UTF-8", "en-US");
    expect("POSIX.UTF-8", "en-US");
    expect("C@euro", "en-US");
    expect("", "en-US");
    expect(nullptr, "en-US");
    expect(".UTF-8", "en-US");
    expect("en_US.UTF-8", "en-US");
    expect("en_GB", "en-GB");
    expect("fr_FR@euro", "fr-FR");
    expect("ja_JP.eucJP", "ja-JP");
    expect("de_DE.ISO-8859-1@euro", "de-DE");
    expect("pt_BR", "pt-BR");
    expect("ja", "ja");

    if (argc > 1) {
        std::ifstream file(argv[1]);
        std::stringstream text;
        text << file.rdbuf();
        std::string cmake = text.str();
        check(!cmake.empty(), "PlatformWiiU.cmake read");
        check(cmake.find("wiiu/LanguageWiiU.cpp") != std::string::npos, "WTF builds wiiu/LanguageWiiU.cpp");
        check(cmake.find("unix/LanguageUnix.cpp") == std::string::npos, "WTF doesn't build unix/LanguageUnix.cpp");
    }

    printf("%s\n", failures ? "locale-language-test: FAIL" : "locale-language-test: all passed");
    return failures ? 1 : 0;
}
