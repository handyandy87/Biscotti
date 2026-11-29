# webtest for the console, linked against the WiiU build of the engine and its libraries:
#   cmake -S webtest -B build/webtest -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/WiiU.cmake
cmake_minimum_required(VERSION 3.20)
project(webtest C CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../espresso/espresso.cmake")

set(ENGINE_BUILD "${CMAKE_CURRENT_SOURCE_DIR}/../build/jsc-wiiu" CACHE PATH "the WiiU build of the engine")
set(ENGINE_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../src/webkitty/Source" CACHE PATH "webkitty's sources, for Biscotti.h")
set(ICU_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../build/icu-wiiu-install" CACHE PATH "the WiiU ICU install")
set(DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../build/deps-wiiu" CACHE PATH "where deps/build.sh installs")

set(MEDIA "${CMAKE_CURRENT_SOURCE_DIR}/../media")
# FfmpegDemuxer, Fmp4Demuxer, AudioDecoder, AudioOutput and audio/ come from the engine, which
# plays Web Audio and MSE through them.
add_executable(webtest main.cpp ../present/profiler.cpp standin.cpp ../present/Screen.cpp ../present/ComposedPage.cpp ../present/GamePadInput.cpp
    "${MEDIA}/PagePlayer.cpp"
    "${MEDIA}/Router.cpp"
    "${MEDIA}/StreamPlayer.cpp"
    "${MEDIA}/FfmpegBackend.cpp"
    "${MEDIA}/VodReader.cpp"
    "${MEDIA}/CurlRangeFetcher.cpp"
    "${MEDIA}/HardwareH264.cpp"
    "${MEDIA}/SoftwareVideo.cpp"
    "${MEDIA}/FakeVideo.cpp"
    "${MEDIA}/FfmpegVideo.cpp"
    "${MEDIA}/ThreadWatch.cpp"
    "${MEDIA}/HlsStream.cpp"
    "${MEDIA}/Hls.cpp"
    "${MEDIA}/HlsSubtitles.cpp"
    "${MEDIA}/WebVtt.cpp"
    "${MEDIA}/Cea608.cpp"
    "${MEDIA}/CurlFetcher.cpp"
    "${MEDIA}/TsDemuxer.cpp"
    "${MEDIA}/H264.cpp"
    "${MEDIA}/Mpeg2.cpp"
    "${MEDIA}/moonlight/decode.c")
set_target_properties(webtest PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(webtest PRIVATE -O2 -Wall)
target_include_directories(webtest PRIVATE "${ENGINE_SOURCE}/WebKitLegacy/wiiu" "${DEPS_PREFIX}/include/cairo"
    "${DEPS_PREFIX}/include/freetype2" "${DEPS_PREFIX}/include" ../present "${MEDIA}")
# main.cpp's __wrap_abort logs the call stack before wut's abort takes the console down.
target_link_options(webtest PRIVATE -Wl,--wrap=abort)

# Allocation timing for the player's trace: the link sends malloc, free, realloc, calloc and
# memalign through libwiiucompat's timing wrappers. On whenever the libwiiucompat here has them, so a
# deps build from before them still links, and the build configures again when it changes.
option(MALLOC_TIMING "link allocations through libwiiucompat's timing wrappers when it has them" ON)
set(WIIUCOMPAT "${DEPS_PREFIX}/lib/libwiiucompat.a")
set(MALLOC_WRAPPERS "")
if(MALLOC_TIMING AND EXISTS "${WIIUCOMPAT}")
    file(STRINGS "${WIIUCOMPAT}" MALLOC_WRAPPERS LIMIT_COUNT 1 REGEX "__wrap_memalign")
endif()
if(MALLOC_WRAPPERS)
    target_link_options(webtest PRIVATE -Wl,--wrap=malloc,--wrap=free,--wrap=realloc,--wrap=calloc,--wrap=memalign)
    message(STATUS "Allocation timing: on")
else()
    message(STATUS "Allocation timing: off")
endif()
if(EXISTS "${WIIUCOMPAT}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${WIIUCOMPAT}")
endif()

set(DEPS_LIBRARIES cairo pixman-1 fontconfig freetype harfbuzz-icu harfbuzz png16 jpeg webpdemux webp sharpyuv
    woff2dec woff2common brotlidec brotlicommon xml2 sqlite3 curl nghttp2 ssl crypto psl avformat avcodec swresample avutil wiiucompat)
list(TRANSFORM DEPS_LIBRARIES PREPEND "${DEPS_PREFIX}/lib/lib")
list(TRANSFORM DEPS_LIBRARIES APPEND ".a")

# One group, since the engine's libraries and theirs call into each other in both directions.
target_link_libraries(webtest PRIVATE
    -Wl,--start-group
    "${ENGINE_BUILD}/lib/libWebKitLegacy.a"
    "${ENGINE_BUILD}/lib/libWebCore.a"
    "${ENGINE_BUILD}/lib/libPAL.a"
    "${ENGINE_BUILD}/lib/libJavaScriptCore.a"
    "${ENGINE_BUILD}/lib/libWTF.a"
    ${DEPS_LIBRARIES}
    "${ICU_PREFIX}/lib/libicui18n.a"
    "${ICU_PREFIX}/lib/libicuuc.a"
    "${ICU_PREFIX}/lib/libicudata.a"
    "${DEVKITPRO}/portlibs/ppc/lib/libz.a"
    -Wl,--end-group
)

# OpenSSL seeds its DRBG from libwiiucompat's getentropy but refers to it only weakly, which pulls
# nothing out of an archive. Without it every TLS handshake fails with "Insufficient randomness".
target_link_options(webtest PRIVATE -Wl,--require-defined=getentropy)

# Run before elf2rpl, and each deletes the ELF when it fails: a section aligned past what the loader
# gives its segment gets the whole RPX refused on the console, an __init or __fini that calls
# through a stub inside itself runs its table forever, a stub in front of libgcc's register save
# helpers corrupts the saved CR of every function that calls it, and a stwcx. without a dcbst in
# front of it isn't atomic between Espresso's cores.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# check-stwcx.py reads the link's map for the object or archive member each function is from.
target_link_options(webtest PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/webtest.map")
add_custom_command(TARGET webtest POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../jsctest/check-alignment.py" "$<TARGET_FILE:webtest>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-crt-calls.py" "$<TARGET_FILE:webtest>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-savres-calls.py" "$<TARGET_FILE:webtest>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-stwcx.py" "$<TARGET_FILE:webtest>" "${CMAKE_CURRENT_BINARY_DIR}/webtest.map"
    VERBATIM)

# Prints how much of the loader's 64 MiB code area the app takes, warns past 58 MiB and
# deletes the ELF past 62 MiB.
add_custom_command(TARGET webtest POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-codearea.py" "$<TARGET_FILE:webtest>"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-malloc-lock.py" "$<TARGET_FILE:webtest>"
    VERBATIM)

# The FFmpeg codecs the app registers, and the code area it may take. The baseline JIT, in a
# JSC_JIT=1 build, takes about 1.4 MiB more, and the DFG, in a JSC_DFG=1 build, about 3.1 MiB on
# top of that.
set(ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/..")
include("${ENGINE_DIR}/ffmpeg-set.cmake")
# The linked size rounded up, plus 1.0 MiB, then 1.0 less for the OpenSSL and SQLite cuts and JSC's cold
# directories at -Os, which ffmpeg_set gives back when they are off. Raising it past 58 needs a look
# at what grew.
set(CODEAREA_TYPE web)
set(CODEAREA_BUDGET_MIB 51.2)
set(CODEAREA_JIT_BUDGET_MIB 51.8)
set(CODEAREA_DFG_BUDGET_MIB 55.8)
ffmpeg_set(webtest today)

# The app's /vol/content: ICU's data and the images WebCore asks for by name in resources/, the
# engine's roots curl checks HTTPS against as CA_BUNDLE, and any files in EXTRA_ROOTS, a root for a
# name HOST_MAP sends elsewhere for one.
set(CA_BUNDLE "/etc/ssl/cert.pem" CACHE FILEPATH "PEM root certificates, shipped as ca-bundle.crt")
set(EXTRA_ROOTS "" CACHE STRING "more PEM root certificates for the app to trust, a list of files")
set(CONTENT_DIR "${CMAKE_CURRENT_BINARY_DIR}/content")
file(MAKE_DIRECTORY "${CONTENT_DIR}/resources")
foreach(image missingImage panIcon textAreaResizeCorner)
    configure_file("${ENGINE_SOURCE}/WebCore/Resources/${image}.png" "${CONTENT_DIR}/resources/${image}.png" COPYONLY)
endforeach()
configure_file("${ICU_PREFIX}/share/icu/70.1/icudt70b.dat" "${CONTENT_DIR}/resources/icudt70b.dat" COPYONLY)
if(EXISTS "${CA_BUNDLE}")
    configure_file("${CA_BUNDLE}" "${CONTENT_DIR}/ca-bundle.crt" COPYONLY)
else()
    message(WARNING "No ${CA_BUNDLE}, so HTTPS pages won't load. Set CA_BUNDLE to a PEM bundle.")
endif()

# EXTRA_ROOTS ship as extra-roots.crt, which the app hands the engine at startup.
if(EXTRA_ROOTS)
    set(extras "")
    foreach(extra IN LISTS EXTRA_ROOTS)
        file(READ "${extra}" more)
        string(APPEND extras "${more}\n")
    endforeach()
    # Copied over only when it changed, so the file doesn't look new on every configure.
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/extra-roots.crt" "${extras}")
    configure_file("${CMAKE_CURRENT_BINARY_DIR}/extra-roots.crt" "${CONTENT_DIR}/extra-roots.crt" COPYONLY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${EXTRA_ROOTS})
else()
    file(REMOVE "${CONTENT_DIR}/extra-roots.crt")
endif()

wut_create_rpx(webtest)
wut_create_wuhb(webtest CONTENT "${CONTENT_DIR}" NAME "Web test" SHORTNAME "Web test")
