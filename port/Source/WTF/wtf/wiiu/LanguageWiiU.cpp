// The engine's own language list, in place of unix/LanguageUnix.cpp, which turns newlib's
// "C.UTF-8" into "C". Biscotti::setLanguages overrides it.

#include "config.h"
#include <wtf/Language.h>

#include <locale.h>
#include <wtf/Vector.h>
#include <wtf/text/WTFString.h>
#include "LocaleLanguage.h"

namespace WTF {

Vector<String> platformUserPreferredLanguages(ShouldMinimizeLanguages)
{
    return { String::fromUTF8(Biscotti::languageFromLocale(setlocale(LC_CTYPE, nullptr)).c_str()) };
}

} // namespace WTF
