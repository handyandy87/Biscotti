// Mac checks for the page scale and layout: the range, the fallbacks, the address the page reads.
//   ui-page-test

#include "UiPage.h"

#include <cstdio>
#include <map>
#include <string>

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
    std::string note;
    check(Present::parseUiScale(nullptr, &note) == 1.0 && note.empty(), "no scale is 1");
    check(Present::parseUiScale("", &note) == 1.0 && note.empty(), "an empty scale is 1");
    check(Present::parseUiScale("1.15", &note) == 1.15 && note.empty(), "1.15 is taken");
    check(Present::parseUiScale("1", &note) == 1.0 && note.empty(), "1 is taken");
    check(Present::parseUiScale("1.25", &note) == 1.25, "1.25 is the top");
    note.clear();
    check(Present::parseUiScale("1.3", &note) == 1.0 && !note.empty(), "1.3 is refused with a note");
    note.clear();
    check(Present::parseUiScale("0.8", &note) == 1.0 && !note.empty(), "0.8 is refused");
    note.clear();
    check(Present::parseUiScale("big", &note) == 1.0 && !note.empty(), "text is refused");
    note.clear();
    check(Present::parseUiScale("1.2x", &note) == 1.0 && !note.empty(), "trailing text is refused");
    check(Present::parseUiScale("nan") == 1.0, "nan is refused");

    check(Present::parseLayout(nullptr).empty(), "no layout is auto");
    check(Present::parseLayout("auto").empty(), "auto is auto");
    check(Present::parseLayout("tv") == "tv", "tv");
    check(Present::parseLayout("gamepad") == "gamepad", "gamepad");
    note.clear();
    check(Present::parseLayout("phone", &note).empty() && !note.empty(), "phone is refused with a note");

    std::map<std::string, std::string> env { { "APP_UI_SCALE", "1.2" }, { "APP_LAYOUT", "gamepad" } };
    auto getEnv = [&](const char* name) -> const char* {
        auto found = env.find(name);
        return found == env.end() ? nullptr : found->second.c_str();
    };
    auto options = Present::readUiPageOptions(getEnv, "APP_UI_SCALE", "APP_LAYOUT");
    check(options.scale == 1.2 && options.layout == "gamepad" && options.note.empty(), "both read from the environment");
    check(Present::pageQuery(options) == "view=gamepad&scale=1.200", "the query has both");
    env["APP_UI_SCALE"] = "9";
    env["APP_LAYOUT"] = "x";
    options = Present::readUiPageOptions(getEnv, "APP_UI_SCALE", "APP_LAYOUT");
    check(options.scale == 1.0 && options.layout.empty(), "bad values fall back");
    check(options.note.find("APP_UI_SCALE=") == 0 && options.note.find("; APP_LAYOUT=") != std::string::npos, "the note names both");
    check(Present::pageQuery(options).empty(), "the defaults make no query");

    Present::UiPageOptions only;
    only.scale = 1.1;
    check(Present::pageQuery(only) == "scale=1.100", "a scale alone");
    only.scale = 1.0;
    only.layout = "tv";
    check(Present::pageQuery(only) == "view=tv", "a layout alone");

    check(Present::withQuery("file:///a/index.html", "view=tv") == "file:///a/index.html?view=tv", "query added");
    check(Present::withQuery("file:///a/index.html?x=1", "view=tv") == "file:///a/index.html?x=1&view=tv", "query joined");
    check(Present::withQuery("https://h/p#top", "scale=1.100") == "https://h/p?scale=1.100#top", "query goes before the fragment");
    check(Present::withQuery("https://h/p", "") == "https://h/p", "no query leaves it");

    check(Present::zoomScript(1.0).empty(), "no zoom script at 1");
    check(Present::zoomScript(1.2) == "document.documentElement.style.zoom=1.200;", "zoom script");

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
