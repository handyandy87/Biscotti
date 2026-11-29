# vodtest for the console: FfmpegBackend from media/, with FFmpeg and curl over OpenSSL from
# build/deps-wiiu, and nothing of WebKit's past the Player interface in BiscottiPlayer.h.
#   cmake -S vodtest -B build/vodtest -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/WiiU.cmake
cmake_minimum_required(VERSION 3.20)
project(vodtest C CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../espresso/espresso.cmake")

set(DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../build/deps-wiiu" CACHE PATH "where deps/build.sh installs")
set(MEDIA "${CMAKE_CURRENT_SOURCE_DIR}/../media")

include("${CMAKE_CURRENT_SOURCE_DIR}/../core.cmake")

add_executable(vodtest main.cpp Runner.cpp
    "${MEDIA}/FfmpegBackend.cpp"
    "${MEDIA}/EndWatch.cpp"
    "${MEDIA}/FakeVideo.cpp"
    "${MEDIA}/FfmpegVideo.cpp"
    "${MEDIA}/HlsSubtitles.cpp"
    "${MEDIA}/WebVtt.cpp")
set_target_properties(vodtest PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(vodtest PRIVATE -O2 -Wall)
target_include_directories(vodtest PRIVATE .)
add_biscotti_core(vodtest COMPONENTS app audio media net)

# The loader refuses the whole RPX with error 160-2203 when a section asks for more alignment than
# it gives, and a stwcx. without a dcbst in front of it isn't atomic between Espresso's cores, so
# the checks delete the ELF instead.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# check-stwcx.py reads the link's map for the object or archive member each function is from.
target_link_options(vodtest PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/vodtest.map")
add_custom_command(TARGET vodtest POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../jsctest/check-alignment.py" "$<TARGET_FILE:vodtest>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-stwcx.py" "$<TARGET_FILE:vodtest>" "${CMAKE_CURRENT_BINARY_DIR}/vodtest.map"
    VERBATIM)

# Prints how much of the loader's 64 MiB code area the app takes, warns past 58 MiB and
# deletes the ELF past 62 MiB.
add_custom_command(TARGET vodtest POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-codearea.py" "$<TARGET_FILE:vodtest>"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-malloc-lock.py" "$<TARGET_FILE:vodtest>"
    VERBATIM)

# The FFmpeg codecs the app registers, and the code area it may take.
set(ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/..")
include("${ENGINE_DIR}/ffmpeg-set.cmake")
set(CODEAREA_TYPE native)
set(CODEAREA_BUDGET_MIB 5.5)
ffmpeg_set(vodtest today)

# The app's /vol/content: the roots curl checks HTTPS against, Mozilla's as fetch.sh gets them
# from curl, for the VOD's usher and CDN hosts.
set(CA_BUNDLE "${CMAKE_CURRENT_SOURCE_DIR}/../src/cacert-2026-09-25.pem" CACHE FILEPATH "PEM root certificates, shipped as ca-bundle.crt")
set(CONTENT_DIR "${CMAKE_CURRENT_BINARY_DIR}/content")
file(MAKE_DIRECTORY "${CONTENT_DIR}")
if(EXISTS "${CA_BUNDLE}")
    configure_file("${CA_BUNDLE}" "${CONTENT_DIR}/ca-bundle.crt" COPYONLY)
else()
    message(WARNING "No ${CA_BUNDLE}, so an HTTPS VOD won't load. Set CA_BUNDLE to a PEM bundle.")
endif()

wut_create_rpx(vodtest)
wut_create_wuhb(vodtest CONTENT "${CONTENT_DIR}" NAME "VOD test" SHORTNAME "VOD test")
