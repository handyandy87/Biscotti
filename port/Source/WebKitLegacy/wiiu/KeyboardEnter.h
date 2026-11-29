// Whether OK on the system keyboard also sends Enter to the field it typed into. An input always
// takes it. A textarea only when it's a search or chat box: enterkeyhint send, search or go, or
// rows="1" with no other hint. Any other textarea keeps OK as done, since Enter there is a new
// line. The Enter is a go, never a line break, and OK with nothing typed sends none. Plain C++ so
// the Mac can test it.

#pragma once

#include <cctype>
#include <cstring>
#include <string>

namespace Biscotti {

// ASCII case-insensitive, as enterkeyhint's values are.
inline bool enterKeyHintIs(const std::string& hint, const char* name)
{
    size_t length = strlen(name);
    if (hint.size() != length)
        return false;
    for (size_t i = 0; i < length; ++i) {
        if (tolower(static_cast<unsigned char>(hint[i])) != name[i])
            return false;
    }
    return true;
}

// rows is the textarea's rows attribute, -1 when it has none.
inline bool enterOnOk(bool textarea, const std::string& enterKeyHint, int rows)
{
    if (!textarea)
        return true;
    if (enterKeyHintIs(enterKeyHint, "send") || enterKeyHintIs(enterKeyHint, "search") || enterKeyHintIs(enterKeyHint, "go"))
        return true;
    return enterKeyHint.empty() && rows == 1;
}

// Nothing but white space, or empty.
inline bool blank(const std::string& text)
{
    return text.find_first_not_of(" \t\r\n\v\f") == std::string::npos;
}

// A one-row textarea's text with its line breaks gone: the ones at either end are dropped and a run
// inside is one space.
inline std::string singleLine(const std::string& text)
{
    std::string out;
    bool pending = false;
    for (char c : text) {
        if (c == '\n' || c == '\r') {
            pending = !out.empty();
            continue;
        }
        if (pending)
            out.push_back(' ');
        pending = false;
        out.push_back(c);
    }
    return out;
}

// Whether OK sends Enter once committed is in the field. go is the KEYBOARD_OK_GO switch: off
// brings back an Enter after every OK on a field that takes it.
inline bool enterAfterOk(bool fieldTakesEnter, const std::string& committed, bool go)
{
    return fieldTakesEnter && (!go || !blank(committed));
}

} // namespace Biscotti
