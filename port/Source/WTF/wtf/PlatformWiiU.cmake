# The generic and POSIX pieces the JSCOnly port uses, plus the MorphOS ones for a system with no
# paged memory and no signals, which Cafe OS shares.
list(APPEND WTF_SOURCES
    generic/MainThreadGeneric.cpp
    generic/MemoryFootprintGeneric.cpp
    generic/MemoryPressureHandlerGeneric.cpp
    generic/RunLoopGeneric.cpp
    generic/WorkQueueGeneric.cpp

    morphos/MappedFileDataMorphOS.cpp
    morphos/Signals.cpp

    posix/CPUTimePOSIX.cpp
    posix/FileHandlePOSIX.cpp
    posix/FileSystemPOSIX.cpp
    posix/ThreadingPOSIX.cpp

    text/unix/TextBreakIteratorInternalICUUnix.cpp

    unix/LoggingUnix.cpp
    unix/UniStdExtrasUnix.cpp

    wiiu/AsyncFileHandleWiiU.cpp
    wiiu/LanguageWiiU.cpp
    wiiu/MemoryWatchdogWiiU.cpp
    wiiu/OSAllocatorWiiU.cpp
    wiiu/ScriptTimingWiiU.cpp
)

# The memory watchdog's header, which WebKitLegacy and jsctest start it through.
list(APPEND WTF_PUBLIC_HEADERS wiiu/MemoryWatchdog.h)

# Strict alignment, like WebCore and JavaScriptCore, for the float and double loads Espresso stops
# the app for when they aren't aligned.
list(APPEND WTF_COMPILE_OPTIONS -mstrict-align)

# libwiiucompat's header from build/deps-wiiu, for the thread placement table new threads take
# their core and priority from.
find_path(WIIUCOMPAT_INCLUDE_DIR wiiucompat.h REQUIRED)
list(APPEND WTF_PRIVATE_INCLUDE_DIRECTORIES ${WIIUCOMPAT_INCLUDE_DIR})
