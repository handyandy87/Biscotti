// Mac checks for Pressable.h, the rule View::pressableAt() runs on what's under a tap: a link, a
// button and a div with cursor: pointer are pressed, plain text isn't, and the cases around them.
// The page side is browsertest's sound check on the console.
//
//   make pressable-test

#include "Pressable.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace Biscotti;

static int failures;

static void check(bool ok, const char* name, int got = 0)
{
    printf("%s %s%s\n", ok ? "PASS" : "FAIL", name, ok ? "" : (" (got " + std::to_string(got) + ")").c_str());
    if (!ok)
        ++failures;
}

static PressableFacts tag(const char* name)
{
    PressableFacts facts;
    facts.tag = name;
    return facts;
}

static PressableFacts pointer(const char* name)
{
    PressableFacts facts = tag(name);
    facts.pointer = true;
    return facts;
}

int main()
{
    // The four elements of the console check's page, each with body and html outside it.
    PressableFacts link = pointer("a");
    link.link = true;
    int got = pressableTarget({ link, tag("body"), tag("html") });
    check(got == 0, "a link is pressed", got);
    got = pressableTarget({ tag("button"), tag("body"), tag("html") });
    check(got == 0, "a button is pressed", got);
    got = pressableTarget({ pointer("div"), tag("body"), tag("html") });
    check(got == 0, "a div with cursor: pointer is pressed", got);
    got = pressableTarget({ tag("p"), tag("body"), tag("html") });
    check(got == -1, "plain text isn't", got);

    // Text inside a link: the span inherits the pointer, and the link is what's pressed.
    got = pressableTarget({ pointer("span"), link, tag("body"), tag("html") });
    check(got == 1, "a span in a link presses the link", got);
    // A button in a pointer card is the button.
    got = pressableTarget({ tag("button"), pointer("div"), tag("body") });
    check(got == 0, "a button in a pointer card is the button", got);
    // Pointer children of a pointer card give the outermost card, so a lift on a sibling counts.
    got = pressableTarget({ pointer("img"), pointer("div"), pointer("li"), tag("ul"), tag("body") });
    check(got == 2, "a run of pointer elements gives the outermost", got);
    // A run broken by a plain element stops there, and a control further out still wins.
    got = pressableTarget({ pointer("span"), tag("div"), pointer("section"), tag("body") });
    check(got == 0, "a pointer run ends at a plain element", got);
    got = pressableTarget({ pointer("span"), tag("div"), tag("button"), tag("body") });
    check(got == 2, "a control further out than a broken run wins", got);
    // A pointer on body or html doesn't make the whole page pressable.
    got = pressableTarget({ tag("p"), pointer("body"), pointer("html") });
    check(got == -1, "cursor: pointer on body isn't pressable", got);
    got = pressableTarget({ pointer("p"), pointer("body"), pointer("html") });
    check(got == 0, "a pointer element in a pointer body is, but not past it", got);

    // Roles.
    PressableFacts role = tag("div");
    role.role = "button";
    check(pressableTarget({ role }) == 0, "role=button");
    role.role = "  tab selected";
    check(pressableTarget({ role }) == 0, "the first token of the role counts");
    role.role = "presentation button";
    check(pressableTarget({ role }) == -1, "only the first token");
    role.role = "heading";
    check(pressableTarget({ role }) == -1, "role=heading isn't");

    // Inputs.
    PressableFacts input = tag("input");
    for (const char* type : { "button", "submit", "reset", "checkbox", "radio", "image", "color", "file", "range" }) {
        input.inputType = type;
        check(pressableTarget({ input }) == 0, (std::string("input type=") + type).c_str());
    }
    input.inputType = "text";
    check(pressableTarget({ input }) == -1, "input type=text isn't");
    input.inputType = "hidden";
    check(pressableTarget({ input }) == -1, "input type=hidden isn't");
    check(pressableTarget({ tag("select") }) == 0, "a select is");
    check(pressableTarget({ tag("summary") }) == 0, "a summary is");

    // Text fields and disabled controls stop the walk, even inside a link.
    PressableFacts field = tag("textarea");
    field.editable = true;
    check(pressableTarget({ field, link }) == -1, "a textarea in a link isn't pressed");
    PressableFacts disabled = tag("button");
    disabled.disabled = true;
    check(pressableTarget({ disabled, pointer("div") }) == -1, "a disabled button isn't, nor its card");
    check(pressableTarget({}) == -1, "nothing under the finger");

    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
