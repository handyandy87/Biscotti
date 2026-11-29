#include "WebVtt.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace Media::WebVtt {

namespace {

constexpr double kWrap = 8589934592.0 / 90000;

std::vector<std::string> lines(const std::string& text)
{
    std::vector<std::string> out;
    size_t at = 0;
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0)
        at = 3;
    std::string line;
    for (; at < text.size(); ++at) {
        char c = text[at];
        if (c == '\r' || c == '\n') {
            out.push_back(line);
            line.clear();
            if (c == '\r' && at + 1 < text.size() && text[at + 1] == '\n')
                ++at;
            continue;
        }
        line += c;
    }
    if (!line.empty())
        out.push_back(line);
    return out;
}

bool isSpace(char c)
{
    return c == ' ' || c == '\t';
}

std::string trim(const std::string& text)
{
    size_t from = 0;
    size_t to = text.size();
    while (from < to && isSpace(text[from]))
        ++from;
    while (to > from && isSpace(text[to - 1]))
        --to;
    return text.substr(from, to - from);
}

// "MPEGTS:900000,LOCAL:00:00:00.000", in either order.
void readMap(const std::string& value, Segment& segment)
{
    size_t at = 0;
    bool mpegts = false;
    bool local = false;
    while (at < value.size()) {
        size_t comma = value.find(',', at);
        std::string part = trim(value.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
        if (part.compare(0, 7, "MPEGTS:") == 0) {
            segment.mpegts = strtoull(part.c_str() + 7, nullptr, 10);
            mpegts = true;
        } else if (part.compare(0, 6, "LOCAL:") == 0) {
            double time = parseTimestamp(part.substr(6));
            if (time >= 0) {
                segment.local = time;
                local = true;
            }
        }
        if (comma == std::string::npos)
            break;
        at = comma + 1;
    }
    segment.hasMap = mpegts && local;
}

bool readTiming(const std::string& line, Cue& cue)
{
    size_t arrow = line.find("-->");
    if (arrow == std::string::npos)
        return false;
    cue.start = parseTimestamp(trim(line.substr(0, arrow)));
    std::string rest = trim(line.substr(arrow + 3));
    size_t space = 0;
    while (space < rest.size() && !isSpace(rest[space]))
        ++space;
    cue.end = parseTimestamp(rest.substr(0, space));
    cue.settings = trim(rest.substr(space));
    return cue.start >= 0 && cue.end >= 0;
}

} // namespace

double parseTimestamp(const std::string& text)
{
    // Two or three fields, the last with exactly three digits after the point.
    unsigned long fields[3] = { 0, 0, 0 };
    int count = 0;
    size_t at = 0;
    while (true) {
        size_t start = at;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9')
            ++at;
        if (at == start || count == 3)
            return -1;
        fields[count++] = strtoul(text.substr(start, at - start).c_str(), nullptr, 10);
        if (at < text.size() && text[at] == ':') {
            ++at;
            continue;
        }
        break;
    }
    if (count < 2 || at >= text.size() || text[at] != '.')
        return -1;
    ++at;
    if (text.size() - at != 3)
        return -1;
    for (size_t digit = at; digit < text.size(); ++digit) {
        if (text[digit] < '0' || text[digit] > '9')
            return -1;
    }
    double millis = strtoul(text.c_str() + at, nullptr, 10) / 1000.0;
    unsigned long hours = count == 3 ? fields[0] : 0;
    unsigned long minutes = fields[count - 2];
    unsigned long seconds = fields[count - 1];
    if (minutes > 59 || seconds > 59)
        return -1;
    return hours * 3600.0 + minutes * 60.0 + seconds + millis;
}

std::string formatTimestamp(double seconds)
{
    long long millis = seconds > 0 ? std::llround(seconds * 1000) : 0;
    char text[32];
    snprintf(text, sizeof(text), "%02lld:%02lld:%02lld.%03lld", millis / 3600000, millis / 60000 % 60,
        millis / 1000 % 60, millis % 1000);
    return text;
}

bool parse(const std::string& text, Segment& segment)
{
    segment = { };
    auto all = lines(text);
    if (all.empty() || all[0].compare(0, 6, "WEBVTT") != 0 || (all[0].size() > 6 && !isSpace(all[0][6])))
        return false;
    size_t at = 1;
    for (; at < all.size() && !all[at].empty(); ++at) {
        if (all[at].compare(0, 16, "X-TIMESTAMP-MAP=") == 0)
            readMap(all[at].substr(16), segment);
    }
    while (at < all.size()) {
        while (at < all.size() && all[at].empty())
            ++at;
        size_t blockStart = at;
        while (at < all.size() && !all[at].empty())
            ++at;
        if (blockStart == at)
            break;
        // The timing line is the first or, after an id, the second.
        size_t timing = blockStart;
        if (all[timing].find("-->") == std::string::npos)
            ++timing;
        if (timing >= at || all[timing].find("-->") == std::string::npos)
            continue;
        Cue cue;
        if (!readTiming(all[timing], cue))
            continue;
        if (timing > blockStart)
            cue.id = all[blockStart];
        for (size_t line = timing + 1; line < at; ++line) {
            if (line > timing + 1)
                cue.text += '\n';
            cue.text += all[line];
        }
        segment.cues.push_back(std::move(cue));
    }
    return true;
}

double mediaShift(const Segment& segment, double near)
{
    if (!segment.hasMap)
        return 0;
    double origin = segment.mpegts / 90000.0;
    origin += std::round((near - origin) / kWrap) * kWrap;
    return origin - segment.local;
}

std::string block(const Cue& cue, double start, double end)
{
    std::string out;
    // An id can't hold "-->", and a line with it would read as the timing line.
    if (!cue.id.empty() && cue.id.find("-->") == std::string::npos)
        out += cue.id + '\n';
    out += formatTimestamp(start) + " --> " + formatTimestamp(end);
    if (!cue.settings.empty())
        out += ' ' + cue.settings;
    out += '\n';
    out += cue.text;
    out += "\n\n";
    return out;
}

} // namespace Media::WebVtt
