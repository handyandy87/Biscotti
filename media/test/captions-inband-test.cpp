// Checks for the captions a player finds in the stream itself:
//
//   captions-inband-test
//
// WebVTT segments the way HLS subtitle renditions carry them: a header with X-TIMESTAMP-MAP, CRLF
// lines, a byte order mark, cue ids, settings, NOTE blocks, hours left off and timing lines that
// don't read, then a cue written back as a block at new times, and the map's shift across the 33-bit
// wrap. Then 608: access units built as Annex B with an A/53 SEI in front of the slice, escaped
// where the bytes call for it, carrying CC1 pop-on, roll-up and paint-on captions, doubled control
// codes, special and extended characters and CC2 that has to stay off the screen, and the Track
// that turns them into cues and the caption showing at a time. Exits 1 on any failure.

#include "Cea608.h"
#include "WebVtt.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++failures;
}

bool near(double a, double b)
{
    return std::fabs(a - b) < 1e-6;
}

void webVtt()
{
    using namespace Media::WebVtt;
    printf("WebVTT segments\n");
    check(near(parseTimestamp("01:02:03.456"), 3723.456), "a timestamp with hours");
    check(near(parseTimestamp("02:03.456"), 123.456), "a timestamp without hours");
    check(near(parseTimestamp("100:00:00.000"), 360000), "hours past two digits");
    check(parseTimestamp("1:2.3") < 0, "too few digits after the point is refused");
    check(parseTimestamp("00:60.000") < 0, "60 seconds is refused");
    check(parseTimestamp("abc") < 0, "a word is refused");
    check(formatTimestamp(3723.456) == "01:02:03.456", "a time written back");
    check(formatTimestamp(-1) == "00:00:00.000", "a negative time comes out as 0");

    std::string text = "\xEF\xBB\xBFWEBVTT\r\nX-TIMESTAMP-MAP=LOCAL:00:00:00.000,MPEGTS:900000\r\n\r\n"
                       "NOTE a comment --> that isn't a cue\r\n\r\n"
                       "first\r\n00:00:01.000 --> 00:00:03.500 line:85% align:center\r\nHello <i>there</i>\r\nsecond line\r\n\r\n"
                       "00:04.000 --> 00:05.000\r\nNo id\r\n\r\n"
                       "broken\r\n00:00:06 --> 00:00:07.000\r\nleft out\r\n";
    Segment segment;
    check(parse(text, segment), "a segment reads");
    check(segment.hasMap && segment.mpegts == 900000 && near(segment.local, 0), "its map, LOCAL first");
    check(segment.cues.size() == 2, "two cues, the NOTE and the broken timing left out");
    if (segment.cues.size() == 2) {
        auto& first = segment.cues[0];
        check(first.id == "first" && near(first.start, 1) && near(first.end, 3.5), "the first cue's id and times");
        check(first.settings == "line:85% align:center", "its settings as they came");
        check(first.text == "Hello <i>there</i>\nsecond line", "its two lines");
        check(segment.cues[1].id.empty() && near(segment.cues[1].start, 4), "the second has no id");
        check(block(first, 11, 13.5) == "first\n00:00:11.000 --> 00:00:13.500 line:85% align:center\nHello <i>there</i>\nsecond line\n\n",
            "a cue written back at new times");
        check(block(segment.cues[1], 4, 5) == "00:00:04.000 --> 00:00:05.000\nNo id\n\n", "one with no id or settings");
    }
    check(near(mediaShift(segment, 0), 10), "MPEGTS 900000 shifts the cues 10 s onto the media clock");
    Segment wrapped;
    parse("WEBVTT\nX-TIMESTAMP-MAP=MPEGTS:90000,LOCAL:00:00:00.000\n\n00:00:00.000 --> 00:00:01.000\nx\n", wrapped);
    double wrap = 8589934592.0 / 90000;
    check(near(mediaShift(wrapped, wrap + 0.5), wrap + 1), "a map just past the wrap lands next to a clock past it");
    Segment none;
    parse("WEBVTT - a title\n\n00:00:02.000 --> 00:00:03.000\nplain\n", none);
    check(!none.hasMap && near(mediaShift(none, 50), 0) && none.cues.size() == 1, "no map leaves the times alone");
    check(!parse("WEBVTTX\n", none), "WEBVTTX isn't a header");
    check(!parse("<html>", none), "an HTML page isn't a segment");
}

// Odd parity in the top bit, the way 608 sends every byte.
uint8_t parity(uint8_t byte)
{
    byte &= 0x7F;
    int ones = 0;
    for (int bit = 0; bit < 7; ++bit)
        ones += (byte >> bit) & 1;
    return ones % 2 ? byte : byte | 0x80;
}

struct Pair {
    uint8_t first;
    uint8_t second;
    // cc_type: 0 for field 1, 1 for field 2.
    uint8_t type { 0 };
};

void escape(const std::vector<uint8_t>& rbsp, std::vector<uint8_t>& out)
{
    int zeros = 0;
    for (uint8_t byte : rbsp) {
        if (zeros >= 2 && byte <= 3) {
            out.push_back(3);
            zeros = 0;
        }
        out.push_back(byte);
        zeros = byte ? 0 : zeros + 1;
    }
}

// An access unit: delimiter, SEI with the pairs, then an IDR slice's first bytes. after puts a
// second SEI behind the slice, which has to be left alone.
std::vector<uint8_t> unit(const std::vector<Pair>& pairs, bool after = false, bool zerosFirst = false)
{
    std::vector<uint8_t> payload = { 0xB5, 0x00, 0x31, 'G', 'A', '9', '4', 0x03,
        static_cast<uint8_t>(0x40 | pairs.size()), 0xFF };
    for (auto& pair : pairs) {
        payload.push_back(static_cast<uint8_t>(0xFC | pair.type));
        payload.push_back(parity(pair.first));
        payload.push_back(parity(pair.second));
    }
    payload.push_back(0xFF);
    std::vector<uint8_t> rbsp;
    if (zerosFirst) {
        // user_data_unregistered, all zeros, which the escaping breaks up.
        rbsp.push_back(0x05);
        rbsp.push_back(20);
        rbsp.insert(rbsp.end(), 20, 0x00);
    }
    rbsp.push_back(0x04);
    rbsp.push_back(static_cast<uint8_t>(payload.size()));
    rbsp.insert(rbsp.end(), payload.begin(), payload.end());
    rbsp.push_back(0x80);
    std::vector<uint8_t> sei = { 0x00, 0x00, 0x00, 0x01, 0x06 };
    escape(rbsp, sei);
    std::vector<uint8_t> out = { 0x00, 0x00, 0x00, 0x01, 0x09, 0xF0 };
    out.insert(out.end(), sei.begin(), sei.end());
    std::vector<uint8_t> slice = { 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x00, 0x33 };
    out.insert(out.end(), slice.begin(), slice.end());
    if (after)
        out.insert(out.end(), sei.begin(), sei.end());
    return out;
}

std::vector<Pair> chars(const std::string& text)
{
    std::vector<Pair> out;
    for (size_t at = 0; at < text.size(); at += 2)
        out.push_back({ static_cast<uint8_t>(text[at]), static_cast<uint8_t>(at + 1 < text.size() ? text[at + 1] : 0) });
    return out;
}

// A control code, sent twice the way encoders do.
void control(std::vector<Pair>& pairs, uint8_t first, uint8_t second)
{
    pairs.push_back({ first, second });
    pairs.push_back({ first, second });
}

std::string feedAll(Media::Cea608::Decoder& decoder, const std::vector<Pair>& pairs)
{
    for (auto& pair : pairs)
        decoder.feed(parity(pair.first), parity(pair.second));
    return decoder.text();
}

void sei()
{
    printf("A/53 SEI\n");
    std::vector<Pair> pairs = { { 0x14, 0x20 }, { 0x14, 0x20 }, { 'H', 'I' }, { 0x00, 0x03, 1 } };
    auto bytes = unit(pairs, true);
    std::vector<uint16_t> found;
    Media::Cea608::fieldOnePairs(bytes.data(), bytes.size(), found);
    check(found.size() == 3, "three field 1 pairs, field 2 and the SEI after the slice left out");
    check(found.size() == 3 && found[2] == (parity('H') << 8 | parity('I')), "in order, parity on");

    // A payload of zeros in front gets emulation prevention bytes, which have to come out again
    // for the sizes to add up.
    auto escaped = unit(pairs, false, true);
    found.clear();
    Media::Cea608::fieldOnePairs(escaped.data(), escaped.size(), found);
    check(escaped.size() > unit(pairs).size() + 22 && found.size() == 3, "escaped bytes read back, the payload behind them found");

    std::vector<uint8_t> other = unit(pairs);
    other[15] = 0x2F;
    found.clear();
    Media::Cea608::fieldOnePairs(other.data(), other.size(), found);
    check(found.empty(), "another provider's T.35 gets nothing");
}

void decoder()
{
    using Media::Cea608::Decoder;
    printf("608 decoder\n");
    Decoder decoder;
    std::vector<Pair> pairs;
    control(pairs, 0x14, 0x20);
    control(pairs, 0x14, 0x2E);
    control(pairs, 0x14, 0x70);
    auto hello = chars("HELLO");
    pairs.insert(pairs.end(), hello.begin(), hello.end());
    check(feedAll(decoder, pairs).empty(), "pop-on stays off the screen while it loads");
    pairs.clear();
    control(pairs, 0x14, 0x2F);
    check(feedAll(decoder, pairs) == "HELLO", "EOC shows it, the doubled EOC counted once");
    check(decoder.firstRow() == 15, "on row 15");
    pairs.clear();
    control(pairs, 0x14, 0x2C);
    check(feedAll(decoder, pairs).empty(), "EDM clears it");

    decoder.reset();
    pairs.clear();
    control(pairs, 0x14, 0x25);
    control(pairs, 0x14, 0x2D);
    auto one = chars("ONE");
    pairs.insert(pairs.end(), one.begin(), one.end());
    check(feedAll(decoder, pairs) == "ONE", "roll-up shows as it comes");
    pairs.clear();
    control(pairs, 0x14, 0x2D);
    auto two = chars("TWO");
    pairs.insert(pairs.end(), two.begin(), two.end());
    check(feedAll(decoder, pairs) == "ONE\nTWO", "a CR rolls it up a row");
    pairs.clear();
    control(pairs, 0x14, 0x2D);
    auto three = chars("THREE");
    pairs.insert(pairs.end(), three.begin(), three.end());
    check(feedAll(decoder, pairs) == "TWO\nTHREE", "two rows of roll-up keep the last two");
    check(decoder.firstRow() == 14, "on rows 14 and 15");
    pairs.clear();
    control(pairs, 0x14, 0x21);
    check(feedAll(decoder, pairs) == "TWO\nTHRE", "a backspace takes one off");

    decoder.reset();
    pairs.clear();
    control(pairs, 0x14, 0x29);
    control(pairs, 0x11, 0x72);
    auto tune = chars("A");
    pairs.insert(pairs.end(), tune.begin(), tune.end());
    control(pairs, 0x11, 0x37);
    auto e = chars("E");
    pairs.insert(pairs.end(), e.begin(), e.end());
    control(pairs, 0x12, 0x21);
    pairs.push_back({ 0x5C, 0x7E });
    check(feedAll(decoder, pairs) == "A\xE2\x99\xAA\xC3\x89\xC3\xA9\xC3\xB1", "paint-on, a note, E made into an accent, and the basic set's own");
    check(decoder.firstRow() == 2, "the preamble's row 2");
    pairs.clear();
    control(pairs, 0x1C, 0x2C);
    auto other = chars("CC2");
    pairs.insert(pairs.end(), other.begin(), other.end());
    check(feedAll(decoder, pairs) == "A\xE2\x99\xAA\xC3\x89\xC3\xA9\xC3\xB1", "CC2's erase and text stay off CC1's screen");
    pairs.clear();
    control(pairs, 0x14, 0x2C);
    check(feedAll(decoder, pairs).empty(), "CC1 again");

    decoder.reset();
    pairs.clear();
    control(pairs, 0x14, 0x2A);
    auto words = chars("TEXT");
    pairs.insert(pairs.end(), words.begin(), words.end());
    control(pairs, 0x14, 0x29);
    control(pairs, 0x13, 0x50);
    auto shown = chars("ON");
    pairs.insert(pairs.end(), shown.begin(), shown.end());
    check(feedAll(decoder, pairs) == "ON", "text mode's characters never show");
    check(decoder.firstRow() == 12, "row 12 from 0x13 0x50");
}

void feedUnits(Media::Cea608::Track& track, const std::vector<Pair>& pairs, double time)
{
    auto bytes = unit(pairs);
    track.accessUnit(bytes.data(), bytes.size(), time);
    track.flush();
}

void track()
{
    printf("608 track\n");
    Media::Cea608::Track track(7);
    std::vector<Pair> pairs;
    feedUnits(track, { { 0x00, 0x00 } }, 0);
    check(!track.seen(), "padding alone isn't a caption");
    control(pairs, 0x14, 0x20);
    control(pairs, 0x14, 0x70);
    auto hi = chars("HI");
    pairs.insert(pairs.end(), hi.begin(), hi.end());
    feedUnits(track, pairs, 1.0);
    check(track.seen() && track.takeCues().empty(), "seen, nothing up yet");
    pairs.clear();
    control(pairs, 0x14, 0x2F);
    feedUnits(track, pairs, 2.0);
    auto cues = track.takeCues();
    check(cues.size() == 1 && cues[0].track == 7 && cues[0].text == "HI" && near(cues[0].start, 2) && std::isinf(cues[0].end),
        "EOC opens a cue at its unit's time");
    uint64_t id = cues.empty() ? 0 : cues[0].id;
    check(!cues.empty() && near(cues[0].line, 10 + 14 * 80.0 / 15), "on row 15's line");
    pairs.clear();
    control(pairs, 0x14, 0x2C);
    feedUnits(track, pairs, 4.0);
    cues = track.takeCues();
    check(cues.size() == 1 && cues[0].id == id && near(cues[0].end, 4), "EDM closes the same cue");

    unsigned changes = 0;
    check(track.at(1.5, changes).empty() && changes == 0, "nothing shows before 2 s");
    double shownAt = -1;
    check(track.at(2.5, changes, &shownAt) == "HI" && changes == 1 && near(shownAt, 2), "HI at 2.5 s, up since 2 s");
    check(track.at(3.5, changes, &shownAt) == "HI" && near(shownAt, 2), "still up since 2 s a second poll later");
    check(track.at(5, changes).empty() && changes == 2, "gone at 5 s");

    pairs.clear();
    control(pairs, 0x14, 0x25);
    control(pairs, 0x14, 0x2D);
    feedUnits(track, pairs, 6.0);
    feedUnits(track, chars("AB"), 6.0);
    feedUnits(track, chars("CD"), 6.1);
    feedUnits(track, chars("EF"), 6.2);
    cues = track.takeCues();
    check(cues.size() == 1 && cues[0].text == "AB", "roll-up typed a pair a frame makes one cue to start");
    feedUnits(track, { { 0x00, 0x00 } }, 6.35);
    cues = track.takeCues();
    check(cues.size() == 2 && cues[0].text == "AB" && near(cues[0].end, 6.35) && cues[1].text == "ABCDEF",
        "the rest comes once it settles");
    track.reset(7.0);
    cues = track.takeCues();
    check(cues.size() == 1 && near(cues[0].end, 7) && cues[0].text == "ABCDEF", "a reset closes what's up");
    check(track.at(8, changes).empty(), "and nothing shows after it");

    // Decode order I P B B: the B pictures' pairs go first on screen.
    Media::Cea608::Track ordered;
    std::vector<Pair> start;
    control(start, 0x14, 0x29);
    control(start, 0x14, 0x70);
    auto units = std::vector<std::pair<double, std::vector<Pair>>> { { 10.0, start }, { 10.3, chars("CD") },
        { 10.1, chars("AB") }, { 10.2, chars("BC") } };
    for (auto& [time, unitPairs] : units) {
        auto bytes = unit(unitPairs);
        ordered.accessUnit(bytes.data(), bytes.size(), time);
    }
    check(ordered.takeCues().empty(), "held while four units are in");
    ordered.flush();
    ordered.flush();
    auto heard = ordered.takeCues();
    check(heard.size() == 1 && heard[0].text == "AB" && near(heard[0].start, 10.1), "the B picture's pair shows first");
    auto padding = unit({ { 0x00, 0x00 } });
    for (int frame = 0; frame < 5; ++frame)
        ordered.accessUnit(padding.data(), padding.size(), 10.6 + frame * 0.1);
    heard = ordered.takeCues();
    check(heard.size() == 2 && heard[1].text == "ABBCCD", "then the rest in presentation order");
}

} // namespace

int main()
{
    webVtt();
    sei();
    decoder();
    track();
    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
