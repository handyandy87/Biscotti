// biscottiplayer's rules with no console in them: which files the list shows, the clock text, the
// seek step, the progress bar's geometry and the list's selection. The Mac test checks them.

#pragma once

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

namespace BiscottiPlayer {

constexpr double kSeekSeconds = 10;

// .mp4, .m4v and .ts in any case, and nothing hidden.
inline bool isMediaName(const std::string& name)
{
    if (name.empty() || name[0] == '.')
        return false;
    size_t dot = name.rfind('.');
    if (dot == std::string::npos)
        return false;
    std::string extension = name.substr(dot + 1);
    for (char& c : extension)
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return extension == "mp4" || extension == "m4v" || extension == "ts";
}

// "0:07", "12:34" and "1:02:03". Negative and not-a-number count as 0.
inline std::string formatTime(double seconds)
{
    if (!(seconds > 0))
        seconds = 0;
    long total = static_cast<long>(seconds);
    char text[32];
    if (total >= 3600)
        snprintf(text, sizeof(text), "%ld:%02ld:%02ld", total / 3600, total / 60 % 60, total % 60);
    else
        snprintf(text, sizeof(text), "%ld:%02ld", total / 60, total % 60);
    return text;
}

// Where a seek of delta from position lands. Never before 0, and never past a hair before the end
// when the length is known, so a seek forward at the end doesn't skip the last picture.
inline double seekTarget(double position, double delta, double duration)
{
    double target = position + delta;
    if (duration > 0)
        target = std::min(target, std::max(0.0, duration - 0.5));
    return std::max(0.0, target);
}

// 0 to 1, 0 when the length isn't known.
inline double progress(double position, double duration)
{
    if (!(duration > 0))
        return 0;
    return std::max(0.0, std::min(1.0, position / duration));
}

// The filled part of a bar width pixels wide.
inline int filledWidth(double position, double duration, int width)
{
    return static_cast<int>(progress(position, duration) * width);
}

// The list's cursor: which entry is selected and which rows show. Up past the first goes to the
// last and down past the last goes to the first.
struct ListView {
    int count { 0 };
    int rows { 1 };
    int selected { 0 };
    int first { 0 };

    void move(int step)
    {
        if (count <= 0)
            return;
        selected = ((selected + step) % count + count) % count;
        settle();
    }
    void settle()
    {
        if (selected < first)
            first = selected;
        if (selected >= first + rows)
            first = selected - rows + 1;
        first = std::max(0, std::min(first, std::max(0, count - rows)));
    }
};

// The name for a row: a long one keeps its end, where the extension is, with "..." in front.
inline std::string shortName(const std::string& name, size_t most)
{
    if (name.size() <= most || most < 4)
        return name;
    return "..." + name.substr(name.size() - (most - 3));
}

} // namespace BiscottiPlayer
