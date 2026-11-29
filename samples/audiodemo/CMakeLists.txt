# audiodemo: Biscotti::Audio's sample, a native app on the Biscotti core's app, audio, input, screen and draw2d
# components, with no WebKit.
#   cmake -S samples/audiodemo -B build/audiodemo -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/WiiU.cmake
cmake_minimum_required(VERSION 3.20)
project(audiodemo C CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../../espresso/espresso.cmake")

set(DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../../build/deps-wiiu" CACHE PATH "where deps/build.sh installs")
include("${CMAKE_CURRENT_SOURCE_DIR}/../../core.cmake")

add_executable(audiodemo main.cpp)
set_target_properties(audiodemo PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(audiodemo PRIVATE -O2 -Wall)
add_biscotti_core(audiodemo COMPONENTS app audio input screen draw2d)

# The loader refuses the whole RPX with error 160-2203 when a section asks for more alignment than
# it gives, and a stwcx. without a dcbst in front of it isn't atomic between Espresso's cores, so
# the checks delete the ELF instead.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# check-stwcx.py reads the link's map for the object or archive member each function is from.
target_link_options(audiodemo PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/audiodemo.map")
add_custom_command(TARGET audiodemo POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../jsctest/check-alignment.py" "$<TARGET_FILE:audiodemo>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-stwcx.py" "$<TARGET_FILE:audiodemo>" "${CMAKE_CURRENT_BINARY_DIR}/audiodemo.map"
    VERBATIM)

# Prints how much of the loader's 64 MiB code area the app takes, warns past 58 MiB and
# deletes the ELF past 62 MiB.
add_custom_command(TARGET audiodemo POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-codearea.py" "$<TARGET_FILE:audiodemo>"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-malloc-lock.py" "$<TARGET_FILE:audiodemo>"
    VERBATIM)
set(CODEAREA_TYPE native)
biscotti_native_checks(audiodemo)

wut_create_rpx(audiodemo)
wut_create_wuhb(audiodemo NAME "Audio Demo" SHORTNAME "Audio Demo" CONTENT "${CMAKE_CURRENT_SOURCE_DIR}/content")
