// CEA-608 captions out of H.264: the cc_data an ATSC A/53 user data SEI carries, and a decoder for
// CC1 that keeps the 15 rows of 32 columns the caption screen has, in pop-on, roll-up and paint-on.
// Text mode, CC2 to CC4 and the attributes (color, italics, underline, flash) are left out, so a
// row's text is plain.
#pragma once

#include "TextTracks.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace Media::Cea608 {

// The field 1 byte pairs (CC1 and CC2) of an access unit's A/53 SEI, in Annex B, in order, parity
// bits still on. Stops at the first coded slice, since the SEI goes in front of it.
void fieldOnePairs(const uint8_t* data, size_t size, std::vector<uint16_t>& pairs);

class Decoder {
public:
    static constexpr int kRows = 15;
    static constexpr int kColumns = 32;

    Decoder();
    // One field 1 pair. True when what's on the screen may have changed.
    bool feed(uint8_t first, uint8_t second);
    void reset();

    // The rows showing, top to bottom, trailing spaces cut and empty rows left out, joined with \n.
    std::string text() const;
    // The row number, 1 to 15, of the first row showing, 0 when none is.
    int firstRow() const;

private:
    enum class Mode { PopOn, RollUp, PaintOn, Text };
    using Screen = std::vector<std::u32string>;

    Screen& writing();
    void put(char32_t);
    void control(uint8_t first, uint8_t second);
    void preamble(uint8_t first, uint8_t second);
    void carriageReturn();
    void clear(Screen&);

    Screen m_shown;
    Screen m_hidden;
    Mode m_mode { Mode::PopOn };
    int m_rollRows { 2 };
    int m_row { kRows - 1 };
    int m_column { 0 };
    // The last control pair, which comes twice in a row and counts once; 0 after anything else.
    uint16_t m_lastControl { 0 };
    // Channel 2 is talking, so its characters don't land on channel 1's screen.
    bool m_otherChannel { false };
};

// A stream's CC1 as one text track: access units in, then cues for WebCore, and the caption showing
// at a time for a page that draws its own. A change in roll-up or paint-on less than kSettle after
// the last waits for the next unit past it, so captions typed out a pair a frame don't make a cue
// a frame.
class Track {
public:
    static constexpr double kSettle = 0.3;
    // What a cue list or a change list holds before the oldest go; nothing may be taking them.
    static constexpr size_t kKept = 256;

    explicit Track(int id = 0);

    // Units held to put them in presentation order, enough for a stream with B-frames.
    static constexpr size_t kReorder = 4;

    // A unit's Annex B bytes at its presentation time on the player's timeline, in decode order.
    void accessUnit(const uint8_t* data, size_t size, double time);
    // Decodes the units held for reordering.
    void flush();
    // The stream jumped, a seek or a new session: the decoder starts over and what showed ends at
    // time.
    void reset(double time);
    // Any caption data at all since the track was made.
    bool seen() const { return m_seen; }

    std::vector<TextCue> takeCues();
    // The caption showing at now, empty for none, and a count that moves on each change, for a
    // page polling it. Changes before now are let go. When start is given it gets the time the
    // caption showing came up, on the player's timeline.
    const std::string& at(double now, unsigned& changes, double* start = nullptr);

private:
    struct Held {
        double time;
        std::vector<uint16_t> pairs;
    };
    void decode(const Held&);
    void change(double time, const std::string& text, int row);

    int m_id;
    Decoder m_decoder;
    std::vector<uint16_t> m_pairs;
    std::vector<Held> m_held;
    bool m_seen { false };
    // The text last made a cue, and a change waiting out kSettle.
    std::string m_text;
    int m_row { 0 };
    double m_lastChange { -1 };
    bool m_waiting { false };
    // The cue up now, 0 for none.
    uint64_t m_open { 0 };
    uint64_t m_nextId { 1 };
    double m_openStart { 0 };
    std::vector<TextCue> m_cues;
    struct Change {
        double time;
        std::string text;
    };
    std::deque<Change> m_changes;
    std::string m_showing;
    double m_showingStart { 0 };
    unsigned m_shownChanges { 0 };
};

} // namespace Media::Cea608
