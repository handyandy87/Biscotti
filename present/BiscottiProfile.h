// The sampling profiler as every Biscotti::App has it. With profile.txt in the app's data folder,
// even empty, the app's engine thread is sampled until a frame count or a time limit, and the
// samples go to profile.bin next to it for webtest/profile.py. With no profile.txt nothing starts
// and every call below is one branch on a bool.
//
// profile.txt lines are name=value:
//   interval   microseconds between samples, 100 at least
//   frames     the painted frame to stop after, 0 for no frame limit
//   seconds    the most it runs, 60 at most (a sample's 32-bit tick count covers 69 s)
//   megabytes  room for the samples, 1 at least
//
// start(), mark() and finish() belong to one thread, the one to follow: Profiler::start sets its
// alarm on the calling core and stop cancels it there. That thread has to be pinned to one core.
// The Profiler itself is in profiler.h and is only built for the console; a Mac test passes its
// own ProfileBackend.
//
// Provisional.

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#ifdef __WIIU__
#include "CardFile.h"
#include "profiler.h"
#endif

namespace Biscotti {

struct ProfileSettings {
    unsigned interval { 500 };
    unsigned frames { 5 };
    unsigned seconds { 30 };
    unsigned megabytes { 16 };

    // One line of profile.txt. Lines that aren't name=value with a known name change nothing.
    void read(const char* line)
    {
        char name[32];
        unsigned value;
        if (sscanf(line, " %31[a-z] = %u", name, &value) != 2)
            return;
        if (!strcmp(name, "interval"))
            interval = value < 100 ? 100 : value;
        else if (!strcmp(name, "frames"))
            frames = value;
        else if (!strcmp(name, "seconds"))
            seconds = value > 60 ? 60 : value;
        else if (!strcmp(name, "megabytes"))
            megabytes = value < 1 ? 1 : value;
    }
};

// What the session reaches. An empty one profiles nothing.
struct ProfileBackend {
    // The lines of a file, false when it isn't there.
    std::function<bool(const std::string& path, std::vector<std::string>& lines)> readLines;
    std::function<bool(uint32_t interval, uint32_t bytes, const char* const volatile* step)> start;
    std::function<uint32_t()> ticks;
    std::function<void(const char* label, uint32_t number, uint32_t start, uint32_t end)> mark;
    std::function<void()> stop;
    std::function<bool(const std::string& path, std::string& summary)> write;
    std::function<double()> milliseconds;
    std::function<void(const std::string&)> log;

    // text's lines the way fgets with a 128-byte buffer gives them: through each newline, at most
    // 127 bytes.
    static void splitLines(const std::string& text, std::vector<std::string>& lines)
    {
        for (size_t at = 0; at < text.size();) {
            size_t end = text.find('\n', at);
            end = end == std::string::npos ? text.size() : end + 1;
            if (end - at > 127)
                end = at + 127;
            lines.push_back(text.substr(at, end - at));
            at = end;
        }
    }

    static ProfileBackend console()
    {
        ProfileBackend backend;
#ifdef __WIIU__
        backend.readLines = [](const std::string& path, std::vector<std::string>& lines) {
            std::string text;
            if (!Present::readFile(path, text, 64 * 1024))
                return false;
            splitLines(text, lines);
            return true;
        };
        backend.start = [](uint32_t interval, uint32_t bytes, const char* const volatile* step) {
            return Profiler::start(interval, bytes, step);
        };
        backend.ticks = [] { return Profiler::now(); };
        backend.mark = [](const char* label, uint32_t number, uint32_t start, uint32_t end) {
            Profiler::mark(label, number, start, end);
        };
        backend.stop = [] { Profiler::stop(); };
        backend.write = [](const std::string& path, std::string& summary) { return Profiler::write(path, summary); };
#endif
        return backend;
    }
};

class ProfileSession {
public:
    // directory is where profile.txt is looked for and profile.bin written; empty means never.
    // defaults are the settings a profile.txt line doesn't change.
    ProfileSession(std::string directory, ProfileBackend backend, ProfileSettings defaults = { })
        : m_directory(std::move(directory))
        , m_backend(std::move(backend))
        , m_settings(defaults)
    {
    }

    // For an app that opens its own log and so gave the App no directory.
    void setDirectory(std::string directory) { m_directory = std::move(directory); }

    // On the thread to follow. step points at the app's name for what it's doing, which every sample
    // reads, and has to outlive the session. Returns whether it's sampling. Logs one line when
    // profile.txt is there and nothing when it isn't.
    bool begin(const char* const volatile* step)
    {
        if (m_active || m_directory.empty() || !m_backend.readLines || !m_backend.start)
            return false;
        std::vector<std::string> lines;
        if (!m_backend.readLines(m_directory + "/profile.txt", lines))
            return false;
        for (auto& line : lines)
            m_settings.read(line.c_str());
        if (!m_backend.start(m_settings.interval, m_settings.megabytes * 1024 * 1024, step)) {
            say("profile: no memory to profile with");
            return false;
        }
        m_active = true;
        m_startedAt = m_backend.milliseconds ? m_backend.milliseconds() : 0;
        say("profile: sampling every " + std::to_string(m_settings.interval) + " us to frame " + std::to_string(m_settings.frames)
            + " or " + std::to_string(m_settings.seconds) + " s");
        return true;
    }

    bool active() const { return m_active; }
    const ProfileSettings& settings() const { return m_settings; }

    // Ticks since begin, for a span's start; 0 when off.
    uint32_t ticks() const { return m_active && m_backend.ticks ? m_backend.ticks() : 0; }

    // A moment worth finding in the report, such as a load finishing.
    void mark(const char* label)
    {
        if (!m_active)
            return;
        uint32_t now = ticks();
        span(label, 0, now, now);
    }

    // A frame that began at start (from ticks()) has been drawn. Ends the profile when it was
    // the last one wanted or the time is up. Call it once per frame, after the frame.
    void frame(uint32_t number, uint32_t start)
    {
        if (!m_active)
            return;
        span("frame", number, start, ticks());
        double elapsed = (m_backend.milliseconds ? m_backend.milliseconds() : 0) - m_startedAt;
        if ((m_settings.frames && number >= m_settings.frames) || elapsed >= m_settings.seconds * 1000.0)
            finish();
    }

    // Stops sampling and writes profile.bin. Safe to call when off or already finished.
    void finish()
    {
        if (!m_active)
            return;
        m_active = false;
        if (m_backend.stop)
            m_backend.stop();
        std::string summary;
        if (m_backend.write)
            m_backend.write(m_directory + "/profile.bin", summary);
        say(summary.empty() ? std::string("profile: nothing written") : summary);
    }

private:
    void span(const char* label, uint32_t number, uint32_t start, uint32_t end)
    {
        if (m_backend.mark)
            m_backend.mark(label, number, start, end);
    }
    void say(const std::string& line)
    {
        if (m_backend.log)
            m_backend.log(line);
    }

    std::string m_directory;
    ProfileBackend m_backend;
    ProfileSettings m_settings;
    bool m_active { false };
    double m_startedAt { 0 };
};

} // namespace Biscotti
