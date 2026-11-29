// Mac checks for Present::Captions: a cue's text read into styled lines, and the cues laid out over
// pictures of two sizes, with a measure that gives every character the same width, so each line's
// place can be worked out by hand.

#include "Captions.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

namespace {

namespace C = Present::Captions;

int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

// Half the font size a character, counting UTF-8 characters, not bytes.
double measure(const std::string& text, const C::Style&, double fontSize)
{
    double count = 0;
    for (size_t at = 0; at < text.size(); at += C::charLength(text, at))
        ++count;
    return count * fontSize / 2;
}

Biscotti::MediaCue cue(const std::string& text)
{
    Biscotti::MediaCue out;
    out.text = text;
    return out;
}

void parsing()
{
    auto lines = C::parseCueText("Plain text.");
    check(lines.size() == 1 && lines[0].size() == 1 && lines[0][0].text == "Plain text.", "plain text is one run");

    lines = C::parseCueText("<b>Bold</b>, <i>italic</i>, <u>under</u> and <c.yellow>yellow</c>.");
    check(lines.size() == 1 && lines[0].size() == 8, "each style change starts a run");
    check(lines[0][0].style.bold && !lines[0][1].style.bold, "b styles what it holds and no more");
    check(lines[0][2].style.italic && lines[0][4].style.underline, "i and u style their runs");
    check(lines[0][6].text == "yellow" && lines[0][6].style.color == 0xffff00, "c.yellow colors its run");
    check(lines[0][7].style.color == C::kTextColor, "the color ends with its tag");

    lines = C::parseCueText("Two lines,\nbroken by the cue.");
    check(lines.size() == 2 && lines[1][0].text == "broken by the cue.", "a line break makes a second line");

    lines = C::parseCueText("<v Narrator>A voice</v> and <c.cyan.bg_blue>cyan on blue</c>, &amp; an entity.");
    check(lines[0][0].text == "A voice and ", "v keeps its text and drops the name");
    check(lines[0][1].style.color == 0x00ffff && lines[0][1].style.background && lines[0][1].style.backgroundColor == 0x0000ff,
        "two classes on one c give a color and a background");
    check(lines[0][2].text == ", & an entity.", "&amp; reads as &");

    lines = C::parseCueText("<ruby>表示<rt>ひょうじ</rt></ruby>されます");
    check(lines[0].size() == 1 && lines[0][0].text == "表示されます", "ruby keeps its base text and drops rt");

    lines = C::parseCueText("Karaoke <00:00:01.000>style <lang en>words</lang> <unknown>here</unknown>");
    check(lines[0].size() == 1 && lines[0][0].text == "Karaoke style words here", "timestamps and unknown tags go, their text stays");

    lines = C::parseCueText("<b>left open &lt;3 &#x41;&#66; &nope;");
    check(lines[0][0].style.bold && lines[0][0].text == "left open <3 AB &nope;", "an open tag runs to the end, references decode, unknown ones stay");

    lines = C::parseCueText("<i>a <b>b</i> c");
    check(lines[0].size() == 3 && lines[0][1].style.bold && lines[0][1].style.italic && !lines[0][2].style.bold && !lines[0][2].style.italic,
        "closing an outer tag closes the ones inside it");
}

void wrapping()
{
    // 18 px characters at 36 px, so a 1280 px wide picture's 80% (1024 px, less a 9 px pad at each
    // end) holds 55 of them.
    std::string longText = "A long cue that goes on far past what fits across eighty percent of the picture, so it wraps "
                           "onto the lines below it and keeps going to a fourth one, which the picture has the room to show.";
    auto layout = C::layOut({ cue(longText) }, 1280, 720, 0, measure);
    check(layout.fontSize == 36, "the font is 5% of the picture's height");
    check(layout.lines.size() == 4, "a long cue shows every line the safe area has room for");
    std::string endless;
    for (int word = 0; word < 400; ++word)
        endless += "word ";
    auto endlessLayout = C::layOut({ cue(endless) }, 1280, 720, 0, measure);
    double lineHeight = endlessLayout.lines[0].height;
    check(!endlessLayout.lines.empty() && endlessLayout.lines.size() * lineHeight <= 720 * (1 - 2 * C::kSafeMargin) + 0.01
            && (endlessLayout.lines.size() + 1) * lineHeight > 720 * (1 - 2 * C::kSafeMargin),
        "a cue taller than the picture stops at the safe area's height");
    bool narrow = true;
    for (auto& line : layout.lines)
        narrow = narrow && line.boxWidth <= 1280 * C::kMaxWidth + 0.01;
    check(narrow, "no line's box is wider than 80% of the picture");
    check(layout.lines[0].runs[0].text.back() != ' ', "a wrapped line drops the spaces it ends on");

    // CJK breaks between characters.
    std::string kana;
    for (int i = 0; i < 70; ++i)
        kana += "あ";
    layout = C::layOut({ cue(kana) }, 1280, 720, 0, measure);
    check(layout.lines.size() == 2, "kana with no spaces wraps between characters");

    // The minimum font size wins on a small picture.
    layout = C::layOut({ cue("Small") }, 320, 180, 16, measure);
    check(layout.fontSize == 16, "a small picture gets the minimum font size");
}

void placing()
{
    double width = 1280, height = 720;
    auto layout = C::layOut({ cue("At the bottom") }, width, height, 0, measure);
    auto& bottom = layout.lines.at(0);
    double lineHeight = std::round(36 * C::kLineHeight);
    check(std::fabs(bottom.y + bottom.height - height * (1 - C::kSafeMargin)) < 0.5, "an auto line sits on the safe area's bottom");
    check(std::fabs(bottom.x + bottom.width / 2 - width / 2) < 0.5, "an auto cue is centered");

    auto top = cue("At the top");
    top.line = 0;
    layout = C::layOut({ top }, width, height, 0, measure);
    check(std::fabs(layout.lines.at(0).y - height * C::kSafeMargin) < 0.5, "line 0 is the safe area's top");

    auto left = cue("Left");
    left.align = 0;
    left.position = 10;
    layout = C::layOut({ left }, width, height, 0, measure);
    check(std::fabs(layout.lines.at(0).boxX - width * 0.1) < 0.5, "align start at 10% starts its box at 10%");

    auto edge = cue("Left edge");
    edge.align = 0;
    edge.position = 0;
    layout = C::layOut({ edge }, width, height, 0, measure);
    check(layout.lines.at(0).boxX >= width * C::kSafeMargin - 0.01, "a cue at 0% stays inside the safe area");

    auto right = cue("Right side");
    right.align = 2;
    right.position = 90;
    right.snapToLines = false;
    right.line = 50;
    layout = C::layOut({ right }, width, height, 0, measure);
    auto& line = layout.lines.at(0);
    check(std::fabs(line.boxX + line.boxWidth - width * 0.9) < 0.5, "align end at 90% ends its text box at 90%");
    check(std::fabs(line.y - height / 2) < 0.5, "line 50% puts the top at the middle");

    // Two at once: the first at the bottom, the second above it.
    layout = C::layOut({ cue("First"), cue("Second") }, width, height, 0, measure);
    check(layout.lines.size() == 2 && std::fabs(layout.lines[0].y - layout.lines[1].y - lineHeight) < 0.5, "a second auto cue stacks above the first");

    auto nothing = cue("<c></c>");
    layout = C::layOut({ nothing }, width, height, 0, measure);
    check(layout.lines.empty(), "an empty cue takes no room");

    layout = C::layOut({ cue("One"), top }, width, height, 0, measure);
    auto bounds = C::boundsOf(layout);
    check(bounds.y <= height * C::kSafeMargin + 0.5 && bounds.y + bounds.height >= height * (1 - C::kSafeMargin) - 0.5, "the bounds hold every line");
}

void fitting()
{
    auto picture = C::fitPicture(1920, 816, 1280, 720, 1);
    check(picture.x == 0 && picture.width == 1280 && picture.height == 544 && picture.y == 88, "a wide picture fits the TV with bars above and below");
    picture = C::fitPicture(1920, 816, 1280, 720, 1.5);
    check(picture.y == 0 && picture.height == 720 && picture.x == 0 && picture.width == 1280, "zoomed past the screen, it's cut to the screen");
    picture = C::fitPicture(0, 0, 854, 480, 1);
    check(picture.width == 854 && picture.height == 480, "a picture of no known size takes the screen");
    check(C::liftFor(450, 430) == 20 && C::liftFor(400, 430) == 0, "the lift clears the cover and no more");
}

} // namespace

// A ';' further than 10 bytes on isn't looked for, so a cue of '&'s with no ';' reads in one pass.
void ampersands()
{
    auto lines = C::parseCueText("&#00000065; &#000000065;");
    check(lines.size() == 1 && lines[0][0].text == "A &#000000065;", "a reference ends within 10 bytes of its '&'");
    std::string cue(400000, '&');
    auto started = std::chrono::steady_clock::now();
    lines = C::parseCueText(cue);
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    check(lines.size() == 1 && lines[0][0].text == cue, "a cue of '&'s keeps them");
    check(seconds < 0.5, "a cue of '&'s reads in one pass");
}

int main()
{
    parsing();
    ampersands();
    wrapping();
    placing();
    fitting();
    if (failures) {
        std::printf("captions-test: %d failed\n", failures);
        return 1;
    }
    std::printf("captions-test: all passed\n");
    return 0;
}
