/*
 * Whether what's under a touch is something a tap presses, for the apps' tap sounds. The engine
 * gathers a few facts about each element from the hit node outward and this picks the one that
 * counts. Plain C++, so the Mac can test it.
 *
 * A link, a button, a <select>, a <summary>, a clickable <input> or an element with a pressable
 * ARIA role is pressed itself, the nearest one going outward. Failing that, the outermost of the
 * elements with cursor: pointer next to each other from the hit node outward, never <html> or
 * <body>. A text field, a contenteditable or a disabled control under the finger means nothing is
 * pressed, since the keyboard or nothing answers it.
 */

#pragma once

#include <cstddef>
#include <iterator>
#include <string>
#include <vector>

namespace Biscotti {

struct PressableFacts {
    // The local name, lowercase.
    std::string tag;
    // The role attribute as written.
    std::string role;
    // An <input>'s type, lowercase, empty for anything else.
    std::string inputType;
    // A link with an href.
    bool link { false };
    // cursor: pointer on its style.
    bool pointer { false };
    bool disabled { false };
    // A text field, a textarea or contenteditable.
    bool editable { false };
};

inline bool pressableRole(const std::string& role)
{
    static const char* const kRoles[] = { "button", "link", "checkbox", "radio", "switch", "tab", "menuitem", "menuitemcheckbox",
        "menuitemradio", "option", "treeitem" };
    // The first of the role's tokens is the one that counts.
    size_t start = role.find_first_not_of(" \t\n");
    if (start == std::string::npos)
        return false;
    std::string first = role.substr(start, role.find_first_of(" \t\n", start) - start);
    for (const char* name : kRoles) {
        if (first == name)
            return true;
    }
    return false;
}

inline bool pressableInput(const std::string& type)
{
    static const char* const kTypes[] = { "button", "submit", "reset", "checkbox", "radio", "image", "color", "file", "range" };
    for (const char* name : kTypes) {
        if (type == name)
            return true;
    }
    return false;
}

// Pressed for what it is, not for its cursor.
inline bool pressableControl(const PressableFacts& facts)
{
    if (facts.link || pressableRole(facts.role))
        return true;
    if (facts.tag == "input")
        return pressableInput(facts.inputType);
    return facts.tag == "button" || facts.tag == "select" || facts.tag == "summary";
}

// chain runs from the hit node's element outward. The index of the element a tap presses, -1 for
// none.
inline int pressableTarget(const std::vector<PressableFacts>& chain)
{
    int pointer = -1;
    bool pointerRun = true;
    for (size_t index = 0; index < chain.size(); ++index) {
        const PressableFacts& facts = chain[index];
        if (facts.disabled || facts.editable)
            return -1;
        if (pressableControl(facts))
            return static_cast<int>(index);
        if (facts.tag == "html" || facts.tag == "body")
            break;
        if (pointerRun && facts.pointer)
            pointer = static_cast<int>(index);
        else
            pointerRun = false;
    }
    return pointer;
}

} // namespace Biscotti
