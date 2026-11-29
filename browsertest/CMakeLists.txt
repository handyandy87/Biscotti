# browsertest for the console, linked against the WiiU build of the engine and its libraries:
#   cmake -S browsertest -B build/browsertest -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/WiiU.cmake
cmake_minimum_required(VERSION 3.20)
project(browsertest C CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../espresso/espresso.cmake")

set(ENGINE_BUILD "${CMAKE_CURRENT_SOURCE_DIR}/../build/jsc-wiiu" CACHE PATH "the WiiU build of the engine")
set(ENGINE_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../src/webkitty/Source" CACHE PATH "webkitty's sources, for Biscotti.h")
set(ICU_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../build/icu-wiiu-install" CACHE PATH "the WiiU ICU install")
set(DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../build/deps-wiiu" CACHE PATH "where deps/build.sh installs")

# Each part of the engine has its checks in a file of its own under checks/.
file(GLOB CHECK_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/checks/*.cpp")
add_executable(browsertest main.cpp driver.cpp envfile.cpp watchdog.cpp ${CHECK_SOURCES})
set_target_properties(browsertest PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(browsertest PRIVATE -O2 -Wall)
target_include_directories(browsertest PRIVATE . "${ENGINE_SOURCE}/WebKitLegacy/wiiu" "${DEPS_PREFIX}/include/cairo" "${DEPS_PREFIX}/include")
# main.cpp's __wrap_abort logs the call stack before wut's abort takes the console down.
target_link_options(browsertest PRIVATE -Wl,--wrap=abort)

set(DEPS_LIBRARIES cairo pixman-1 fontconfig freetype harfbuzz-icu harfbuzz png16 jpeg webpdemux webp sharpyuv
    woff2dec woff2common brotlidec brotlicommon xml2 sqlite3 curl nghttp2 ssl crypto psl avformat avcodec swresample avutil wiiucompat)
list(TRANSFORM DEPS_LIBRARIES PREPEND "${DEPS_PREFIX}/lib/lib")
list(TRANSFORM DEPS_LIBRARIES APPEND ".a")

# One group, since the engine's libraries and theirs call into each other in both directions.
target_link_libraries(browsertest PRIVATE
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
target_link_options(browsertest PRIVATE -Wl,--require-defined=getentropy)

# The same checks webtest's link runs, for the same reasons: each deletes the ELF when it fails.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# check-stwcx.py reads the link's map for the object or archive member each function is from.
target_link_options(browsertest PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/browsertest.map")
add_custom_command(TARGET browsertest POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../jsctest/check-alignment.py" "$<TARGET_FILE:browsertest>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-crt-calls.py" "$<TARGET_FILE:browsertest>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-savres-calls.py" "$<TARGET_FILE:browsertest>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-stwcx.py" "$<TARGET_FILE:browsertest>" "${CMAKE_CURRENT_BINARY_DIR}/browsertest.map"
    VERBATIM)

# Prints how much of the loader's 64 MiB code area the app takes, warns past 58 MiB and
# deletes the ELF past 62 MiB.
add_custom_command(TARGET browsertest POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-codearea.py" "$<TARGET_FILE:browsertest>"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-malloc-lock.py" "$<TARGET_FILE:browsertest>"
    VERBATIM)

# The FFmpeg codecs the app registers, and the code area it may take.
set(ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/..")
include("${ENGINE_DIR}/ffmpeg-set.cmake")
# The linked size rounded up, plus 1.0 MiB, then 1.0 less for the OpenSSL and SQLite cuts and JSC's cold
# directories at -Os, which ffmpeg_set gives back when they are off. Raising it past 58 needs a look
# at what grew.
set(CODEAREA_TYPE engine)
set(CODEAREA_BUDGET_MIB 50.8)
set(CODEAREA_JIT_BUDGET_MIB 52.0)
set(CODEAREA_DFG_BUDGET_MIB 55.6)
ffmpeg_set(browsertest today)

# The app's /vol/content: the test pages in tests/, ICU's data and the images WebCore asks for by
# name in resources/, the engine's roots curl checks HTTPS against as CA_BUNDLE, and any files in
# EXTRA_ROOTS. CA_BUNDLE is Mozilla's, as fetch.sh gets it from curl.
set(CA_BUNDLE "${CMAKE_CURRENT_SOURCE_DIR}/../src/cacert-2026-09-25.pem" CACHE FILEPATH "PEM root certificates, shipped as ca-bundle.crt")
set(EXTRA_ROOTS "" CACHE STRING "more PEM root certificates for the app to trust, a list of files")
set(CONTENT_DIR "${CMAKE_CURRENT_BINARY_DIR}/content")
file(MAKE_DIRECTORY "${CONTENT_DIR}/resources" "${CONTENT_DIR}/tests")
foreach(image missingImage panIcon textAreaResizeCorner)
    configure_file("${ENGINE_SOURCE}/WebCore/Resources/${image}.png" "${CONTENT_DIR}/resources/${image}.png" COPYONLY)
endforeach()
configure_file("${ICU_PREFIX}/share/icu/70.1/icudt70b.dat" "${CONTENT_DIR}/resources/icudt70b.dat" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/../webshared/cache-shim.js" "${CONTENT_DIR}/tests/cache-shim.js" COPYONLY)
file(GLOB TEST_PAGES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*")
foreach(page IN LISTS TEST_PAGES)
    get_filename_component(name "${page}" NAME)
    configure_file("${page}" "${CONTENT_DIR}/tests/${name}" COPYONLY)
endforeach()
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

wut_create_rpx(browsertest)
wut_create_wuhb(browsertest CONTENT "${CONTENT_DIR}" NAME "Browser test" SHORTNAME "Browser test")
