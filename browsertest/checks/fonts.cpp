// The console's four fonts: CafeStd for Latin, kana and the kanji it has, and the Chinese, Korean
// and Taiwanese ones for what it lacks. A character no font has draws as a box, and the page tells
// them apart on a canvas.

#include "browsertest.h"
#include "driver.h"

namespace browsertest {

namespace {

void scripts()
{
    beginTest("scripts");
    TestView test;
    test.driver.load(testURL("cjk.html"));
    std::string rest;
    if (!expect(test.driver.logged(0, "cjk ready", rest), "the page is up"))
        return;
    expect(test.driver.run("latin()", "latin ", rest) && rest == "cafestd", "Latin still comes out in CafeStd", rest);
    struct Case {
        const char* name;
        const char* lang;
        const char* text;
    };
    const Case cases[] = {
        { "ja", "ja", "日本語のテキスト" },
        { "ko", "ko", "한국어텍스트" },
        { "zh-CN", "zh-CN", "这们说时" },
        { "zh-TW", "zh-TW", "這們說時" },
        { "unmarked", "", "这们说时한국어" },
    };
    for (auto& one : cases) {
        std::string script = std::string("missing('") + one.name + "', '" + one.lang + "', '" + one.text + "')";
        expect(test.driver.run(script, std::string("missing ") + one.name + " ", rest) && rest == "none", std::string("every character has a font, ") + one.name, rest);
    }
    snapshot(test.view, "scripts");
}

CheckSet checks(200, scripts);

} // namespace

} // namespace browsertest
