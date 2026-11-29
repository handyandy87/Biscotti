#include "Cea608.h"

#include <algorithm>

namespace Media::Cea608 {

namespace {

// The basic set is ASCII but for these.
char32_t basic(uint8_t code)
{
    switch (code) {
    case 0x2A: return 0xE1;
    case 0x5C: return 0xE9;
    case 0x5E: return 0xED;
    case 0x5F: return 0xF3;
    case 0x60: return 0xFA;
    case 0x7B: return 0xE7;
    case 0x7C: return 0xF7;
    case 0x7D: return 0xD1;
    case 0x7E: return 0xF1;
    case 0x7F: return 0x2588;
    default: return code;
    }
}

// 0x11 0x30 to 0x3F. The transparent space shows as a space.
constexpr char32_t kSpecial[16] = { 0xAE, 0xB0, 0xBD, 0xBF, 0x2122, 0xA2, 0xA3, 0x266A, 0xE0, 0x20, 0xE8, 0xE2,
    0xEA, 0xEE, 0xF4, 0xFB };
// 0x12 and 0x13, 0x20 to 0x3F: Spanish and French, then Portuguese and German.
constexpr char32_t kExtended[2][32] = {
    { 0xC1, 0xC9, 0xD3, 0xDA, 0xDC, 0xFC, 0x2018, 0xA1, 0x2A, 0x27, 0x2014, 0xA9, 0x2120, 0x2022, 0x201C, 0x201D,
        0xC0, 0xC2, 0xC7, 0xC8, 0xCA, 0xCB, 0xEB, 0xCE, 0xCF, 0xEF, 0xD4, 0xD9, 0xF9, 0xDB, 0xAB, 0xBB },
    { 0xC3, 0xE3, 0xCD, 0xCC, 0xEC, 0xD2, 0xF2, 0xD5, 0xF5, 0x7B, 0x7D, 0x5C, 0x5E, 0x5F, 0x7C, 0x7E,
        0xC4, 0xE4, 0xD6, 0xF6, 0xDF, 0xA5, 0xA4, 0xA6, 0xC5, 0xE5, 0xD8, 0xF8, 0x250C, 0x2510, 0x2514, 0x2518 },
};
// A preamble's row, 1 to 15, by its first byte's low three bits and its second's 0x20 bit.
constexpr int kPreambleRows[8][2] = { { 11, 11 }, { 1, 2 }, { 3, 4 }, { 12, 13 }, { 14, 15 }, { 5, 6 }, { 7, 8 }, { 9, 10 } };

void appendUtf8(std::string& out, char32_t c)
{
    if (c < 0x80)
        out += static_cast<char>(c);
    else if (c < 0x800) {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

// The bytes of a NAL unit with its emulation prevention bytes taken out.
std::vector<uint8_t> unescape(const uint8_t* data, size_t size)
{
    std::vector<uint8_t> out;
    out.reserve(size);
    int zeros = 0;
    for (size_t at = 0; at < size; ++at) {
        if (zeros >= 2 && data[at] == 3) {
            zeros = 0;
            continue;
        }
        zeros = data[at] ? 0 : zeros + 1;
        out.push_back(data[at]);
    }
    return out;
}

// A user_data_registered_itu_t_t35 payload: ATSC's GA94 cc_data.
void readT35(const uint8_t* data, size_t size, std::vector<uint16_t>& pairs)
{
    if (size < 10 || data[0] != 0xB5 || data[1] != 0x00 || data[2] != 0x31 || data[3] != 'G' || data[4] != 'A'
        || data[5] != '9' || data[6] != '4' || data[7] != 0x03)
        return;
    if (!(data[8] & 0x40))
        return;
    size_t count = data[8] & 0x1F;
    size_t at = 10;
    for (size_t index = 0; index < count && at + 3 <= size; ++index, at += 3) {
        bool valid = data[at] & 0x04;
        if (valid && (data[at] & 0x03) == 0)
            pairs.push_back(static_cast<uint16_t>(data[at + 1] << 8 | data[at + 2]));
    }
}

void readSei(const uint8_t* unit, size_t size, std::vector<uint16_t>& pairs)
{
    auto rbsp = unescape(unit + 1, size - 1);
    size_t at = 0;
    while (at + 2 <= rbsp.size()) {
        if (rbsp[at] == 0x80 && at + 1 == rbsp.size())
            break;
        uint32_t type = 0;
        while (at < rbsp.size() && rbsp[at] == 0xFF)
            type += rbsp[at++];
        if (at >= rbsp.size())
            break;
        type += rbsp[at++];
        uint32_t length = 0;
        while (at < rbsp.size() && rbsp[at] == 0xFF)
            length += rbsp[at++];
        if (at >= rbsp.size())
            break;
        length += rbsp[at++];
        if (length > rbsp.size() - at)
            break;
        if (type == 4)
            readT35(rbsp.data() + at, length, pairs);
        at += length;
    }
}

} // namespace

void fieldOnePairs(const uint8_t* data, size_t size, std::vector<uint16_t>& pairs)
{
    // Start codes, then each unit runs to the next one.
    auto next = [&](size_t from) {
        for (size_t at = from; at + 3 <= size; ++at) {
            if (data[at] == 0 && data[at + 1] == 0 && data[at + 2] == 1)
                return at;
        }
        return size;
    };
    size_t code = next(0);
    while (code < size) {
        size_t start = code + 3;
        if (start >= size)
            break;
        uint8_t type = data[start] & 0x1F;
        if (type >= 1 && type <= 5)
            break;
        size_t end = next(start);
        if (type == 6) {
            size_t length = end - start;
            // A four-byte start code's leading zero belongs to it, not to this unit.
            while (length > 1 && data[start + length - 1] == 0)
                --length;
            readSei(data + start, length, pairs);
        }
        code = end;
    }
}

Decoder::Decoder()
{
    reset();
}

void Decoder::reset()
{
    m_shown.assign(kRows, std::u32string(kColumns, U' '));
    m_hidden.assign(kRows, std::u32string(kColumns, U' '));
    m_mode = Mode::PopOn;
    m_rollRows = 2;
    m_row = kRows - 1;
    m_column = 0;
    m_lastControl = 0;
    m_otherChannel = false;
}

Decoder::Screen& Decoder::writing()
{
    return m_mode == Mode::PopOn ? m_hidden : m_shown;
}

void Decoder::clear(Screen& screen)
{
    for (auto& row : screen)
        row.assign(kColumns, U' ');
}

void Decoder::put(char32_t c)
{
    writing()[m_row][m_column] = c;
    if (m_column < kColumns - 1)
        ++m_column;
}

void Decoder::carriageReturn()
{
    int top = std::max(m_row - m_rollRows + 1, 0);
    for (int row = 0; row < top; ++row)
        m_shown[row].assign(kColumns, U' ');
    for (int row = top; row < m_row; ++row)
        m_shown[row] = m_shown[row + 1];
    m_shown[m_row].assign(kColumns, U' ');
    m_column = 0;
}

void Decoder::preamble(uint8_t first, uint8_t second)
{
    int row = kPreambleRows[first & 0x07][(second & 0x20) ? 1 : 0] - 1;
    if (m_mode == Mode::RollUp) {
        row = std::max(row, m_rollRows - 1);
        if (row != m_row) {
            // The roll-up window moves to end on the new row.
            Screen moved(kRows, std::u32string(kColumns, U' '));
            for (int line = 0; line < m_rollRows; ++line) {
                int from = m_row - line;
                if (from >= 0)
                    moved[row - line] = m_shown[from];
            }
            m_shown = std::move(moved);
        }
    }
    m_row = row;
    m_column = (second & 0x10) ? ((second & 0x0E) >> 1) * 4 : 0;
}

void Decoder::control(uint8_t first, uint8_t second)
{
    switch (second) {
    case 0x20:
        m_mode = Mode::PopOn;
        break;
    case 0x21:
        if (m_column > 0) {
            --m_column;
            writing()[m_row][m_column] = U' ';
        }
        break;
    case 0x24:
        for (int column = m_column; column < kColumns; ++column)
            writing()[m_row][column] = U' ';
        break;
    case 0x25:
    case 0x26:
    case 0x27:
        if (m_mode != Mode::RollUp) {
            clear(m_shown);
            clear(m_hidden);
            m_row = kRows - 1;
        }
        m_mode = Mode::RollUp;
        m_rollRows = second - 0x23;
        m_row = std::max(m_row, m_rollRows - 1);
        m_column = 0;
        break;
    case 0x29:
        m_mode = Mode::PaintOn;
        break;
    case 0x2A:
    case 0x2B:
        m_mode = Mode::Text;
        break;
    case 0x2C:
        clear(m_shown);
        break;
    case 0x2D:
        if (m_mode == Mode::RollUp)
            carriageReturn();
        break;
    case 0x2E:
        clear(m_hidden);
        break;
    case 0x2F:
        std::swap(m_shown, m_hidden);
        m_mode = Mode::PopOn;
        break;
    default:
        break;
    }
    (void)first;
}

bool Decoder::feed(uint8_t first, uint8_t second)
{
    first &= 0x7F;
    second &= 0x7F;
    if (first < 0x10)
        return false;
    if (first < 0x20) {
        uint16_t pair = static_cast<uint16_t>(first << 8 | second);
        if (pair == m_lastControl) {
            m_lastControl = 0;
            return false;
        }
        m_lastControl = pair;
        m_otherChannel = first & 0x08;
        if (m_otherChannel)
            return false;
        bool shown = m_mode != Mode::PopOn;
        if ((first == 0x14 || first == 0x15) && second >= 0x20 && second <= 0x2F) {
            control(first, second);
            return true;
        }
        if (m_mode == Mode::Text)
            return false;
        if (first == 0x17 && second >= 0x21 && second <= 0x23)
            m_column = std::min(m_column + second - 0x20, kColumns - 1);
        else if (first == 0x11 && second >= 0x20 && second <= 0x2F)
            put(U' ');
        else if (first == 0x11 && second >= 0x30 && second <= 0x3F)
            put(kSpecial[second - 0x30]);
        else if ((first == 0x12 || first == 0x13) && second >= 0x20 && second <= 0x3F) {
            // It stands in for the basic character sent before it.
            if (m_column > 0)
                --m_column;
            put(kExtended[first - 0x12][second - 0x20]);
        } else if (second >= 0x40)
            preamble(first, second);
        return shown;
    }
    m_lastControl = 0;
    if (m_otherChannel || m_mode == Mode::Text)
        return false;
    put(basic(first));
    if (second >= 0x20)
        put(basic(second));
    return m_mode != Mode::PopOn;
}

std::string Decoder::text() const
{
    std::string out;
    for (auto& row : m_shown) {
        size_t from = row.find_first_not_of(U' ');
        if (from == std::u32string::npos)
            continue;
        size_t to = row.find_last_not_of(U' ');
        if (!out.empty())
            out += '\n';
        for (size_t at = from; at <= to; ++at)
            appendUtf8(out, row[at]);
    }
    return out;
}

int Decoder::firstRow() const
{
    for (int row = 0; row < kRows; ++row) {
        if (m_shown[row].find_first_not_of(U' ') != std::u32string::npos)
            return row + 1;
    }
    return 0;
}

Track::Track(int id)
    : m_id(id)
{
}

void Track::accessUnit(const uint8_t* data, size_t size, double time)
{
    m_pairs.clear();
    fieldOnePairs(data, size, m_pairs);
    auto at = std::upper_bound(m_held.begin(), m_held.end(), time, [](double value, const Held& held) { return value < held.time; });
    m_held.insert(at, { time, m_pairs });
    if (m_held.size() <= kReorder)
        return;
    Held first = std::move(m_held.front());
    m_held.erase(m_held.begin());
    decode(first);
}

void Track::flush()
{
    auto held = std::move(m_held);
    m_held.clear();
    for (auto& unit : held)
        decode(unit);
}

void Track::decode(const Held& unit)
{
    double time = unit.time;
    bool changed = false;
    for (uint16_t pair : unit.pairs) {
        uint8_t first = pair >> 8;
        uint8_t second = pair & 0xFF;
        if ((first & 0x7F) || (second & 0x7F))
            m_seen = true;
        changed |= m_decoder.feed(first, second);
    }
    if (!changed && !m_waiting)
        return;
    std::string text = m_decoder.text();
    if (text == m_text) {
        m_waiting = false;
        return;
    }
    if (m_lastChange >= 0 && time - m_lastChange < kSettle && time >= m_lastChange) {
        m_waiting = true;
        return;
    }
    m_waiting = false;
    change(time, text, m_decoder.firstRow());
}

void Track::change(double time, const std::string& text, int row)
{
    if (m_open) {
        TextCue cue;
        cue.track = m_id;
        cue.id = m_open;
        cue.start = m_openStart;
        cue.end = std::max(time, m_openStart);
        cue.text = m_text;
        cue.line = m_row ? 10 + (m_row - 1) * 80.0 / Decoder::kRows : NAN;
        m_cues.push_back(std::move(cue));
        m_open = 0;
    }
    m_text = text;
    m_row = row;
    m_lastChange = time;
    if (!text.empty()) {
        m_open = m_nextId++;
        m_openStart = time;
        TextCue cue;
        cue.track = m_id;
        cue.id = m_open;
        cue.start = time;
        cue.text = text;
        // The safe area is the middle 80% of the picture, 15 rows of it.
        cue.line = row ? 10 + (row - 1) * 80.0 / Decoder::kRows : NAN;
        m_cues.push_back(std::move(cue));
    }
    m_changes.push_back({ time, text });
    while (m_changes.size() > kKept)
        m_changes.pop_front();
    if (m_cues.size() > kKept)
        m_cues.erase(m_cues.begin(), m_cues.begin() + static_cast<ptrdiff_t>(m_cues.size() - kKept));
}

void Track::reset(double time)
{
    m_held.clear();
    m_changes.clear();
    if (!m_showing.empty()) {
        m_showing.clear();
        ++m_shownChanges;
    }
    if (!m_text.empty())
        change(time, std::string(), 0);
    m_decoder.reset();
    m_text.clear();
    m_waiting = false;
    m_lastChange = -1;
}

std::vector<TextCue> Track::takeCues()
{
    std::vector<TextCue> out;
    out.swap(m_cues);
    return out;
}

const std::string& Track::at(double now, unsigned& changes, double* start)
{
    while (!m_changes.empty() && m_changes.front().time <= now) {
        if (m_changes.front().text != m_showing) {
            m_showing = std::move(m_changes.front().text);
            m_showingStart = m_changes.front().time;
            ++m_shownChanges;
        }
        m_changes.pop_front();
    }
    changes = m_shownChanges;
    if (start)
        *start = m_showingStart;
    return m_showing;
}

} // namespace Media::Cea608
