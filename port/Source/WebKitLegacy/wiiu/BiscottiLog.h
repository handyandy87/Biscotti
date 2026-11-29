/*
 * The app's log: log.txt in its folder on the SD card and the system log, one line each call. Every
 * line in log.txt reads "[sec.ms] L text", the seconds from the start of the program and L E, W, I
 * or D; the previous run's log stays as log.prev.txt. Callable from any thread. Links against
 * libwiiucompat and nothing else, so an app without the engine can use it.
 *
 * The page's console.log, warn and error reach the same log (see console below) when the app
 * doesn't take them itself through ViewClient::consoleMessage.
 *
 * Env switches (env.txt): LOG_LEVEL=error|warning|info|debug keeps that level and the more
 * important ones (default debug, every line); CONSOLE_LOG=0|1|2 sets what the page's console does
 * (default 1); LOG_MAX_KB caps ordinary log.txt bytes per run (default 0, unlimited).
 *
 * Provisional.
 */

#pragma once

#include <wiiucompat.h>

#include <cstdarg>
#include <cstdint>
#include <string>

namespace Biscotti::Log {

enum class Level {
    Error = WIIU_LOG_ERROR,
    Warning = WIIU_LOG_WARN,
    Info = WIIU_LOG_INFO,
    Debug = WIIU_LOG_DEBUG,
};

// Opens directory/log.txt, making the folder when it's missing, and writes the t0 and SD health
// lines. app starts every line in the system log. Once, before the first line, on the main thread.
inline void start(const char* app, const char* directory) { wiiu_diag_start(app, directory); }
// Writes out what's left and closes the file. The program ends next.
inline void stop() { wiiu_diag_stop(); }

inline void write(Level level, const char* format, ...) __attribute__((format(printf, 2, 3)));
inline void write(Level level, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    wiiu_diag_vline(static_cast<int>(level), format, args);
    va_end(args);
}

// write() for a caller that already has a va_list, such as an app's own variadic wrapper.
inline void vwrite(Level level, const char* format, va_list args) { wiiu_diag_vline(static_cast<int>(level), format, args); }

#define BISCOTTI_LOG_LEVEL_FUNCTION(name, level)                                  \
    inline void name(const char* format, ...) __attribute__((format(printf, 1, 2))); \
    inline void name(const char* format, ...)                                  \
    {                                                                          \
        va_list args;                                                          \
        va_start(args, format);                                                \
        wiiu_diag_vline(static_cast<int>(level), format, args);                \
        va_end(args);                                                          \
    }
BISCOTTI_LOG_LEVEL_FUNCTION(error, Level::Error)
BISCOTTI_LOG_LEVEL_FUNCTION(warning, Level::Warning)
BISCOTTI_LOG_LEVEL_FUNCTION(info, Level::Info)
BISCOTTI_LOG_LEVEL_FUNCTION(debug, Level::Debug)
#undef BISCOTTI_LOG_LEVEL_FUNCTION

// The lowest priority kept; a line less important than this goes nowhere.
inline void setLevel(Level level) { wiiu_diag_set_level(static_cast<int>(level)); }
inline Level level() { return static_cast<Level>(wiiu_diag_level()); }
// Set an app's default before start and env.txt. Crash and abort traces bypass the cap.
inline void setMaxKB(unsigned kb) { wiiu_diag_set_max_kb(kb); }
inline unsigned maxKB() { return wiiu_diag_max_kb(); }
// error, warning (or warn), info or debug in any case. Returns false for anything else.
inline bool levelFromName(const char* name, Level& out)
{
    int found = wiiu_diag_level_from_name(name);
    if (found < 0)
        return false;
    out = static_cast<Level>(found);
    return true;
}

// Milliseconds since the program started, the number in a line's stamp.
inline uint64_t milliseconds() { return wiiu_diag_ms(); }

// The level of a page's console message from JavaScriptCore's MessageLevel: Log, Warning, Error,
// Debug, Info as 0 to 4. console.log and console.info are Info.
inline Level consoleLevel(int messageLevel)
{
    switch (messageLevel) {
    case 1:
        return Level::Warning;
    case 2:
        return Level::Error;
    case 3:
        return Level::Debug;
    default:
        return Level::Info;
    }
}

// A line a page printed: "console source:line text", with the addresses in it cut to no user
// name, no password and nothing after ? or #. The engine calls this for each message when the
// app sets no consoleMessage; an app that does set one can call it too.
inline void console(const std::string& source, unsigned line, Level level, const std::string& text)
{
    wiiu_diag_console(static_cast<int>(level), source.c_str(), line, text.c_str());
}

} // namespace Biscotti::Log
