// The language tag the engine starts with when the app never calls Biscotti::setLanguages: the
// LC_CTYPE locale name as a BCP 47 tag, for Accept-Language and navigator.language. newlib starts
// LC_CTYPE at "C.UTF-8", so the name is cut at '.' and '@' before C and POSIX map to en-US.
// Plain C++, so the Mac can test it.

#pragma once

#include <string>
#include <strings.h>

namespace Biscotti {

inline std::string languageFromLocale(const char* locale)
{
    std::string name = locale ? locale : "";
    name = name.substr(0, name.find_first_of(".@"));
    if (name.empty() || !strcasecmp(name.c_str(), "C") || !strcasecmp(name.c_str(), "POSIX"))
        return "en-US";
    for (auto& character : name) {
        if (character == '_')
            character = '-';
    }
    return name;
}

} // namespace Biscotti
