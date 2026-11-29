# WebCore for the Wii U: the Cairo, curl, FreeType, image decoder, Adwaita and OpenSSL pieces other
# ports share, the MorphOS platform files that never call into MorphOS itself, and Wii U files for
# the rest.
include(platform/Adwaita.cmake)
include(platform/Cairo.cmake)
include(platform/Curl.cmake)
include(platform/FreeType.cmake)
include(platform/ImageDecoders.cmake)
include(platform/OpenSSL.cmake)
include(platform/TextureMapper.cmake)

list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES
    "${WEBCORE_DIR}/platform/generic"
    "${WEBCORE_DIR}/platform/morphos"
    "${WEBCORE_DIR}/platform/graphics/morphos"
    "${WEBCORE_DIR}/platform/graphics/wiiu"
    "${WEBCORE_DIR}/platform/video-codecs"
    "${WEBCORE_DIR}/platform/wiiu"
)

# Built for size: all of an app's code has to fit the loader's 64 MiB code area along with its
# relocation buffer, and smaller code misses Espresso's 32 KiB instruction cache less.
# JavaScriptCore stays at -O2 for the interpreter loop.
list(APPEND WebCore_COMPILE_OPTIONS -Os)

# Espresso takes an alignment exception, which Cafe OS stops the app for, on a float or double
# load or store at an address that isn't a multiple of its size. GCC otherwise folds a memcpy out
# of a byte buffer into one, the way SVGPathByteStreamSource reads its floats. With strict
# alignment it copies memory it can't prove aligned a byte at a time.
list(APPEND WebCore_COMPILE_OPTIONS -mstrict-align)

list(APPEND WebCore_LIBRARIES
    LibXml2::LibXml2
    SQLite::SQLite3
    ZLIB::ZLIB
)

list(APPEND WebCore_SOURCES
    accessibility/morphos/AXObjectCacheMorphOS.cpp
    accessibility/morphos/AccessibilityObjectMorphOS.cpp

    editing/morphos/AutofillElements.cpp
    editing/morphos/EditorMorphOS.cpp

    inspector/LegacyWebSocketInspectorInstrumentation.cpp

    platform/generic/KeyedDecoderGeneric.cpp
    platform/generic/KeyedEncoderGeneric.cpp

    platform/graphics/morphos/DisplayRefreshMonitorMorphOS.cpp
    platform/graphics/morphos/ImageMorphOS.cpp
    platform/graphics/morphos/SystemFontDatabaseMorphOS.cpp

    platform/morphos/MIMETypeRegistryMorphOS.cpp
    platform/morphos/SelectionData.cpp
    platform/morphos/SharedMemoryMorphOS.cpp

    platform/network/morphos/NetworkStateNotifierMorphOS.cpp
    platform/network/wiiu/CurlSSLHandleWiiU.cpp

    platform/text/Hyphenation.cpp
    platform/text/LocaleICU.cpp

    platform/wiiu/ConsoleTextWiiU.cpp
    platform/wiiu/CursorWiiU.cpp
    platform/wiiu/HstsStoreWiiU.cpp
    platform/wiiu/PasteboardWiiU.cpp
    platform/wiiu/PlatformKeyboardEventWiiU.cpp
    platform/wiiu/PlatformScreenWiiU.cpp
    platform/wiiu/TlsAiaWiiU.cpp
    platform/wiiu/UserAgentWiiU.cpp
    platform/wiiu/VideoHoleWiiU.cpp
)

list(APPEND WebCore_PRIVATE_FRAMEWORK_HEADERS
    editing/morphos/AutofillElements.h
    inspector/LegacyWebSocketInspectorInstrumentation.h
    platform/adwaita/ScrollbarThemeAdwaita.h
    platform/morphos/SelectionData.h
    platform/wiiu/HstsStoreWiiU.h
    platform/wiiu/IndexedDBQuotaWiiU.h
    platform/wiiu/SocketSetupWiiU.h
    platform/wiiu/VideoHoleWiiU.h
)

# Web storage on memory, loaded and saved the way the cookie jar is.
list(APPEND WebCore_PRIVATE_FRAMEWORK_HEADERS
    platform/wiiu/CookieJarMemoryWiiU.h
    platform/wiiu/CookieJarSealWiiU.h
    platform/wiiu/SessionHostsWiiU.h
    platform/wiiu/WebStorageMemoryWiiU.h
)

# Form controls drawn from the console browser's own art when the app hands the engine its skin file.
# ControlFactoryWiiU's ControlFactory::create takes the place of Adwaita's.
list(APPEND WebCore_SOURCES
    platform/wiiu/ControlFactoryWiiU.cpp
    platform/wiiu/SkinWiiU.cpp
)
list(APPEND WebCore_PRIVATE_FRAMEWORK_HEADERS
    platform/wiiu/SkinWiiU.h
)

# The media engine and Web Audio's platform pieces. The render theme hands out no media controls,
# so Adwaita's modern controls script and style sheet stay out of the user agent resources.
list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES
    "${WEBCORE_DIR}/platform/audio/wiiu"
    "${CMAKE_SOURCE_DIR}/../../media"
)
list(APPEND WebCore_PRIVATE_FRAMEWORK_HEADERS
    html/track/TextTrackList.h
    html/track/TrackListBase.h
    platform/graphics/wiiu/MediaElementPlayersWiiU.h
    platform/graphics/wiiu/MediaPlayerPrivateWiiU.h
    platform/graphics/wiiu/MediaStartsWiiU.h
)
list(APPEND WebCore_SOURCES
    platform/audio/wiiu/AudioBusWiiU.cpp
    platform/audio/wiiu/AudioDestinationWiiU.cpp
    platform/audio/wiiu/AudioFileReaderWiiU.cpp
    platform/audio/wiiu/AudioLimitsWiiU.cpp
    platform/audio/wiiu/AudioSourceProviderWiiU.cpp
    platform/audio/wiiu/FFTFrameWiiU.cpp

    platform/graphics/wiiu/MediaPlayerPrivateWiiU.cpp
    platform/graphics/wiiu/MediaSampleWiiU.cpp
    platform/graphics/wiiu/MediaSourcePrivateWiiU.cpp
    platform/graphics/wiiu/SourceBufferPrivateWiiU.cpp
    platform/graphics/wiiu/MediaStartsWiiU.cpp
)
# The output and the decoding come from the player's audio code, which WebKitLegacy compiles. Only
# these two files see its folder, since WebCore has headers of the same names as some in it.
set_source_files_properties(
    platform/audio/wiiu/AudioDestinationWiiU.cpp
    platform/audio/wiiu/AudioFileReaderWiiU.cpp
    PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/../../media"
)

# Composite.wav, the HRTF database, as an array in the data area. file(CONFIGURE) only writes the
# file when the bytes change.
file(READ "${WEBCORE_DIR}/platform/audio/resources/Composite.wav" WIIU_HRTF_BYTES HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," WIIU_HRTF_BYTES "${WIIU_HRTF_BYTES}")
file(CONFIGURE OUTPUT "${WebCore_DERIVED_SOURCES_DIR}/HRTFDataWiiU.cpp" CONTENT [[
#include <cstddef>

namespace WebCore {

extern const unsigned char hrtfCompositeWav[];
extern const size_t hrtfCompositeWavSize;

const unsigned char hrtfCompositeWav[] = { @WIIU_HRTF_BYTES@ };
const size_t hrtfCompositeWavSize = sizeof(hrtfCompositeWav);

} // namespace WebCore
]] @ONLY)
list(APPEND WebCore_SOURCES "${WebCore_DERIVED_SOURCES_DIR}/HRTFDataWiiU.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${WEBCORE_DIR}/platform/audio/resources/Composite.wav")

list(REMOVE_ITEM WebCore_USER_AGENT_STYLE_SHEETS ${WebCore_DERIVED_SOURCES_DIR}/ModernMediaControls.css)
list(REMOVE_ITEM WebCore_USER_AGENT_SCRIPTS ${WebCore_DERIVED_SOURCES_DIR}/ModernMediaControls.js)

# TextureMapper's GL: OpenGL ES 2 over GX2, and the shader cache it finds its programs in, which
# glshaders/build.py writes and WIIU_SHADER_CACHE names.
set(WIIU_SHADER_CACHE "" CACHE FILEPATH "the shader cache glshaders/build.py writes")
if (NOT EXISTS "${WIIU_SHADER_CACHE}")
    message(FATAL_ERROR "WIIU_SHADER_CACHE has to name the shader cache glshaders/build.py writes")
endif ()
list(APPEND WebCore_SOURCES
    platform/graphics/wiiu/GLESWiiU.cpp
    platform/graphics/wiiu/ImageDecodeThreadWiiU.cpp
    platform/graphics/wiiu/ImageTraceWiiU.cpp
    platform/graphics/wiiu/PaintWorkersWiiU.cpp
    platform/graphics/wiiu/ShaderCacheWiiU.cpp
)
set_source_files_properties("${WEBCORE_DIR}/platform/graphics/wiiu/ShaderCacheWiiU.cpp" PROPERTIES
    COMPILE_DEFINITIONS "WIIU_SHADER_CACHE=\"${WIIU_SHADER_CACHE}\""
    OBJECT_DEPENDS "${WIIU_SHADER_CACHE}"
)
# GLContext.h stays out of the framework headers, where WebCore's EGL one has the name already.
list(APPEND WebCore_PRIVATE_FRAMEWORK_HEADERS
    platform/graphics/wiiu/GLESWiiU.h
    platform/graphics/wiiu/ImageDecodeQueueWiiU.h
    platform/graphics/wiiu/ImageDecodeThreadWiiU.h
    platform/graphics/wiiu/ImageTraceWiiU.h
    platform/graphics/wiiu/PaintPolicyWiiU.h
    platform/graphics/wiiu/PaintWorkersWiiU.h
)
