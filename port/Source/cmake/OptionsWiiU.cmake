# Wii U: WTF, JavaScriptCore, WebCore and WebKitLegacy as static libraries, built with devkitPPC
# and wut, one process the way webkitty's MorphOS port runs. JavaScriptCore runs on CLoop, with
# only the regexp JIT on PowerPC, off unless env.txt asks. Cairo paints on the CPU; curl and
# OpenSSL do the networking.

set(PROJECT_VERSION_MAJOR 1)
set(PROJECT_VERSION_MINOR 0)
set(PROJECT_VERSION_MICRO 0)
set(PROJECT_VERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_MICRO})

WEBKIT_OPTION_BEGIN()
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_REMOTE_INSPECTOR PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_RESOURCE_USAGE PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(USE_SYSTEM_MALLOC PRIVATE ON)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_JAVASCRIPT_SHELL PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_IMAGE_DIFF PRIVATE OFF)

# <video>, <audio>, MSE and Web Audio, over the Wii U media engine in WebCore/platform/graphics/wiiu
# and the audio pieces in WebCore/platform/audio/wiiu. Element fullscreen is built in, a video's own
# going the same way, and a page gets it only in a Tab whose app says it shows it. Media capture and
# EME stay off.
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_VIDEO PRIVATE ON)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_MEDIA_SOURCE PRIVATE ON)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_WEB_AUDIO PRIVATE ON)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_VIDEO_USES_ELEMENT_FULLSCREEN PRIVATE ON)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_FULLSCREEN_API PRIVATE ON)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_MEDIA_STREAM PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_ENCRYPTED_MEDIA PRIVATE OFF)

# FreeType's GX support reads a font's fvar and gvar tables, and Cairo applies the axes. Adds 18 KB
# of code.
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_VARIATION_FONTS PRIVATE ON)

# The color-scheme property and the supported-color-schemes meta. A page stays light until the app
# calls setDarkModeEnabled. Adds 16 KB of code.
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_DARK_MODE_CSS PRIVATE ON)

# OffscreenCanvas on pages and in workers adds 109 KB of code, which is more than webtest and
# Biscotti Web have left under their budgets with the two flags above on.
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_OFFSCREEN_CANVAS PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_OFFSCREEN_CANVAS_IN_WORKERS PRIVATE OFF)

# Nothing on the console to back these.
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_WEBGL PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_GEOLOCATION PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_NOTIFICATIONS PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_FTPDIR PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_XSLT PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(ENABLE_SMOOTH_SCROLLING PRIVATE OFF)

# Image and font formats that need libraries the port doesn't build.
WEBKIT_OPTION_DEFAULT_PORT_VALUE(USE_AVIF PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(USE_JPEGXL PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(USE_LCMS PRIVATE OFF)
WEBKIT_OPTION_DEFAULT_PORT_VALUE(USE_SKIA_ENCODERS PRIVATE OFF)
WEBKIT_OPTION_END()

set(ENABLE_WEBCORE ON)
set(ENABLE_WEBKIT_LEGACY ON)
set(ENABLE_WEBKIT OFF)
set(ENABLE_WEBINSPECTORUI OFF)
set(ENABLE_WEBGPU OFF)
set(ENABLE_API_TESTS OFF)
set(ENABLE_GRAPHICS_CONTEXT_3D OFF)

set(bmalloc_LIBRARY_TYPE STATIC)
set(WTF_LIBRARY_TYPE STATIC)
set(JavaScriptCore_LIBRARY_TYPE STATIC)
set(PAL_LIBRARY_TYPE STATIC)
set(WebCore_LIBRARY_TYPE STATIC)
set(WebKitLegacy_LIBRARY_TYPE STATIC)

# An RPX is loaded at a fixed address, so there's nothing to gain from PIC but a slower GOT.
set(CMAKE_POSITION_INDEPENDENT_CODE OFF)

set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

# ON pads the lock words cores 0 and 2 take along with the engine off shared 32-byte reservation
# granules: the main RunLoop's, the curl schedulers', a curl request's and ParkingLot's buckets. It
# goes in cmakeconfig.h, which an app compiling against WTF's headers reads too. OFF leaves
# cmakeconfig.h and every compile as they were.
option(WEBKIT_GRANULE_PAD "Pad cross-core lock words off shared reservation granules" OFF)
if (WEBKIT_GRANULE_PAD)
    SET_AND_EXPOSE_TO_BUILD(WEBKIT_GRANULE_PAD 1)
endif ()

SET_AND_EXPOSE_TO_BUILD(USE_GENERIC_EVENT_LOOP 1)
SET_AND_EXPOSE_TO_BUILD(WTF_DEFAULT_EVENT_LOOP 0)

SET_AND_EXPOSE_TO_BUILD(USE_CAIRO ON)
SET_AND_EXPOSE_TO_BUILD(USE_CURL ON)
SET_AND_EXPOSE_TO_BUILD(USE_FREETYPE ON)
SET_AND_EXPOSE_TO_BUILD(USE_HARFBUZZ ON)
SET_AND_EXPOSE_TO_BUILD(USE_OPENSSL ON)
SET_AND_EXPOSE_TO_BUILD(USE_THEME_ADWAITA ON)

# Accelerated compositing through TextureMapper, on the GL layer over GX2 in
# WebCore/platform/graphics/wiiu. The synchronous layer tree, not coordinated graphics, which fits
# WebKitLegacy's one process.
SET_AND_EXPOSE_TO_BUILD(USE_TEXTURE_MAPPER ON)

# wut's newlib has pthreads and the C++ thread support, so nothing extra to link for threads, and
# there's no dynamic loader.
set(CMAKE_THREAD_LIBS_INIT "")
set(CMAKE_DL_LIBS "")

# ICU comes from build/icu-wiiu-install, zlib from devkitPro's ppc portlibs and the rest from
# build/deps-wiiu (CMAKE_PREFIX_PATH). devkitPro's toolchain prefers a package's own CMake config,
# whose target names aren't the ones WebKit's find modules make, so the modules win here.
set(CMAKE_FIND_PACKAGE_PREFER_CONFIG OFF)
find_package(ICU 70.1 REQUIRED COMPONENTS data i18n uc)
find_package(Cairo 1.18 REQUIRED)
find_package(Fontconfig REQUIRED)
find_package(Freetype REQUIRED)
find_package(HarfBuzz REQUIRED COMPONENTS ICU)
find_package(CURL REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(LibPSL REQUIRED)
find_package(LibXml2 REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(ZLIB REQUIRED)
find_package(PNG REQUIRED)
find_package(JPEG REQUIRED)
find_package(WebP REQUIRED COMPONENTS demux)
find_package(WOFF2 REQUIRED COMPONENTS dec)

# Strict alignment for every object the port builds, PAL and the LowLevelInterpreterLib object
# included, which no library's own compile options reach. A float or double load or store at an
# address that isn't a multiple of its size stops the app.
add_compile_options(-mstrict-align)
