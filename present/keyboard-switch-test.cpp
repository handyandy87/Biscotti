// Mac checks for the keyboard's two env.txt switches and the rule for which fields OK sends Enter
// to.
//   keyboard-switch-test

#include "KeyboardEnter.h"
#include "KeyboardSwitch.h"

#include <cstdio>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

} // namespace

int main()
{
    check(Present::keyboardSwitchOn(nullptr), "unset is on");
    check(Present::keyboardSwitchOn("1"), "1 is on");
    check(Present::keyboardSwitchOn(""), "an empty value is on");
    check(Present::keyboardSwitchOn("yes"), "any other value is on");
    check(!Present::keyboardSwitchOn("0"), "0 is off");

    check(Biscotti::enterOnOk(false, "", -1), "an input gets Enter");
    check(Biscotti::enterOnOk(false, "next", -1), "an input gets Enter whatever its hint says");
    check(!Biscotti::enterOnOk(true, "", -1), "a plain textarea gets none");
    check(!Biscotti::enterOnOk(true, "", 2), "a two-row textarea gets none");
    check(!Biscotti::enterOnOk(true, "", 5), "a tall textarea gets none");
    check(Biscotti::enterOnOk(true, "send", -1), "enterkeyhint send gets Enter");
    check(Biscotti::enterOnOk(true, "search", 4), "enterkeyhint search gets Enter at any height");
    check(Biscotti::enterOnOk(true, "go", -1), "enterkeyhint go gets Enter");
    check(Biscotti::enterOnOk(true, "SEND", -1), "the hint is read without regard to case");
    check(!Biscotti::enterOnOk(true, "enter", 1), "enterkeyhint enter keeps a one-row textarea at none");
    check(!Biscotti::enterOnOk(true, "done", 1), "enterkeyhint done keeps a one-row textarea at none");
    check(Biscotti::enterOnOk(true, "", 1), "a one-row textarea with no hint gets Enter");
    check(!Biscotti::enterOnOk(true, "sen", -1), "half a hint is not one");
    check(!Biscotti::enterOnOk(true, "sendx", -1), "a longer word is not one");

    check(Biscotti::blank(""), "empty is blank");
    check(Biscotti::blank(" \t\r\n"), "white space is blank");
    check(!Biscotti::blank(" a "), "a letter isn't blank");
    check(Biscotti::singleLine("\n") == "", "one newline is nothing");
    check(Biscotti::singleLine("\r\ncats\r\n") == "cats", "line breaks at either end go");
    check(Biscotti::singleLine("a\n\nb") == "a b", "a run inside is one space");
    check(Biscotti::singleLine("plain text") == "plain text", "text with no break is unchanged");
    check(Biscotti::enterAfterOk(true, "cats", true), "typed text sends Enter");
    check(!Biscotti::enterAfterOk(true, "", true), "empty sends none");
    check(!Biscotti::enterAfterOk(true, "  \n", true), "white space alone sends none");
    check(Biscotti::enterAfterOk(true, "", false), "with the switch off an empty OK still sends it");
    check(!Biscotti::enterAfterOk(false, "cats", true), "a field that doesn't take Enter gets none");
    check(!Biscotti::enterAfterOk(false, "cats", false), "or with the switch off");

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
