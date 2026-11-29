// Mac checks for what goes to swkbd: control characters, UTF-8 that isn't valid, and the length.
//   keyboard-text-test

#include "KeyboardText.h"

#include <cstdio>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

std::string text(const std::string& in, int max = -1, Present::KeyboardTextChanges* changes = nullptr)
{
    return Present::keyboardText(in, max, changes);
}

// No control character, and every byte part of valid UTF-8, which is all swkbd's UTF-16 needs.
bool clean(const std::string& out)
{
    for (size_t i = 0; i < out.size(); ++i) {
        auto byte = static_cast<unsigned char>(out[i]);
        if (byte < 0x20 || byte == 0x7f)
            return false;
    }
    std::string again = Present::keyboardText(out, -1);
    return again == out;
}

} // namespace

int main()
{
    Present::KeyboardTextChanges changes;

    check(text("hello world") == "hello world", "normal text is unchanged");
    check(text("") == "", "empty stays empty");
    check(text("caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x8e\xae", -1, &changes) == "caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x8e\xae" && !changes.any(),
        "accents, a euro sign and an emoji are unchanged");

    // The reported case: the field holds one newline.
    check(text("\n", -1, &changes) == "" && changes.controls == 1, "a lone newline becomes empty and counts one control");
    check(text("\r\n") == "", "a lone CRLF becomes empty");
    check(text("search\n") == "search", "a trailing newline goes");
    check(text("\nsearch") == "search", "a leading newline goes");
    check(text("\r\n\r\nsearch\r\n\r\n") == "search", "runs at either end all go");
    check(text("one\ntwo") == "one two", "a newline inside is one space");
    check(text("one\r\ntwo") == "one two", "a CRLF inside is one space");
    check(text("one\n\n\ntwo") == "one two", "a run of line breaks inside is one space");
    check(text("a\x0b" "b\x0c" "c") == "a b c", "vertical tab and form feed are line breaks");
    check(text("a\xe2\x80\xa8" "b\xe2\x80\xa9" "c") == "a b c", "line and paragraph separators are line breaks");
    check(text("a\xc2\x85" "b") == "a b", "next line is a line break");
    check(text("a\tb") == "a b", "a tab is a space");
    check(text("ab", -1, &changes) == "ab" && !changes.any(), "no change counts nothing");

    std::string nul("a\0b", 3);
    check(text(nul, -1, &changes) == "ab" && changes.controls == 1, "NUL is removed");
    check(text("a\x01\x02\x1f" "b") == "ab", "the rest below 0x20 are removed");
    check(text("a\x7f" "b") == "ab", "0x7F is removed");
    check(text("a\xc2\x80\xc2\x9f" "b") == "ab", "the C1 controls are removed");
    check(text("\x1b[31mred", -1, &changes) == "[31mred" && changes.controls == 1, "escape is removed");

    // A lone surrogate, UTF-8 style, is three invalid bytes' worth. What matters is that it never
    // comes through as a surrogate.
    std::string surrogate = text("ab\xed\xa0\x80" "cd", -1, &changes);
    check(changes.invalid > 0 && surrogate.find("\xed") == std::string::npos && surrogate.substr(0, 2) == "ab"
            && surrogate.substr(surrogate.size() - 2) == "cd",
        "a lone high surrogate is replaced");
    std::string low = text("\xed\xb0\x80", -1, &changes);
    check(changes.invalid > 0 && low.find("\xed") == std::string::npos, "a lone low surrogate is replaced");
    check(text("a\xff" "b") == "a\xef\xbf\xbd" "b", "a byte that is never UTF-8 becomes U+FFFD");
    check(text("a\x80" "b") == "a\xef\xbf\xbd" "b", "a stray continuation byte becomes U+FFFD");
    check(text("a\xc0\xaf" "b", -1, &changes) != "a/b" && changes.invalid > 0, "an overlong slash is not a slash");
    check(text("a\xe2\x82") == "a\xef\xbf\xbd\xef\xbf\xbd", "a cut short sequence at the end is replaced");
    check(text("a\xf4\x90\x80\x80", -1, &changes).find("\xf4") == std::string::npos && changes.invalid > 0, "past U+10FFFF is replaced");
    check(text("\xf0\x9f\x8e\xae", -1, &changes) == "\xf0\x9f\x8e\xae" && !changes.any(), "a surrogate pair's code point is kept whole");

    check(text("abcdef", 3, &changes) == "abc" && changes.cut == 3, "text is cut to the length");
    check(text("abc", 3) == "abc", "text at the length stays");
    check(text("abc", 0) == "abc", "length 0 is no limit");
    check(text("abc", -1) == "abc", "length -1 is no limit");
    check(text("\xc3\xa9\xc3\xa9\xc3\xa9", 2) == "\xc3\xa9\xc3\xa9", "the length counts characters, not bytes");
    check(text("\xf0\x9f\x8e\xae\xf0\x9f\x8e\xae", 1, &changes).empty() && changes.cut == 2, "an emoji is 2 UTF-16 units, so length 1 holds none");
    check(text("\xf0\x9f\x8e\xae\xf0\x9f\x8e\xae", 2) == "\xf0\x9f\x8e\xae", "length 2 holds one emoji");
    check(text("a\xf0\x9f\x8e\xae", 2) == "a", "an emoji that would go past the length is cut whole");
    check(text("one\ntwo", 4) == "one", "a space that wouldn't leave room for the next character is dropped");
    check(text("one\ntwo", 5) == "one t", "a space and a character fit together");
    check(text("\n\nabcdef", 3) == "abc", "line breaks at the start don't use the length");

    check(clean(text(std::string("x\0\n\r\t\x7f\xff\xed\xa0\x80\xc0\x80 y", 14), 10)), "a pile of everything comes out clean");
    for (int seed = 0; seed < 2000; ++seed) {
        std::string noise;
        unsigned state = 12345u + seed * 2654435761u;
        for (int i = 0; i < 40; ++i) {
            state = state * 1664525u + 1013904223u;
            noise.push_back(static_cast<char>(state >> 24));
        }
        std::string out = text(noise, 25);
        if (!clean(out)) {
            check(false, "random bytes always come out clean");
            break;
        }
        if (seed == 1999)
            check(true, "random bytes always come out clean");
    }

    check(Present::swkbdMaxLength(0) == -1, "a field limit of 0 goes to swkbd as no limit");
    check(Present::swkbdMaxLength(-1) == -1 && Present::swkbdMaxLength(-5) == -1, "no limit stays no limit");
    check(Present::swkbdMaxLength(1) == 1 && Present::swkbdMaxLength(15) == 15, "a real limit goes as it is");
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
