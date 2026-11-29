# draw2d: Biscotti2D's sample, a native app on the Biscotti core's app and draw2d components, with
# no WebKit.
#   cmake -S samples/draw2d -B build/draw2d -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/WiiU.cmake
cmake_minimum_required(VERSION 3.20)
project(draw2d C CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../../espresso/espresso.cmake")

set(DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../../build/deps-wiiu" CACHE PATH "where deps/build.sh installs")
include("${CMAKE_CURRENT_SOURCE_DIR}/../../core.cmake")

add_executable(draw2d main.cpp)
set_target_properties(draw2d PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(draw2d PRIVATE -O2 -Wall)
add_biscotti_core(draw2d COMPONENTS app draw2d)

# The loader refuses the whole RPX with error 160-2203 when a section asks for more alignment than
# it gives, and a stwcx. without a dcbst in front of it isn't atomic between Espresso's cores, so
# the checks delete the ELF instead.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# check-stwcx.py reads the link's map for the object or archive member each function is from.
target_link_options(draw2d PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/draw2d.map")
add_custom_command(TARGET draw2d POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../jsctest/check-alignment.py" "$<TARGET_FILE:draw2d>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-stwcx.py" "$<TARGET_FILE:draw2d>" "${CMAKE_CURRENT_BINARY_DIR}/draw2d.map"
    VERBATIM)

# Prints how much of the loader's 64 MiB code area the app takes, warns past 58 MiB and
# deletes the ELF past 62 MiB.
add_custom_command(TARGET draw2d POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-codearea.py" "$<TARGET_FILE:draw2d>"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-malloc-lock.py" "$<TARGET_FILE:draw2d>"
    VERBATIM)
set(CODEAREA_TYPE native)
biscotti_native_checks(draw2d)

wut_create_rpx(draw2d)
wut_create_wuhb(draw2d NAME "Draw 2D" SHORTNAME "Draw 2D" CONTENT "${CMAKE_CURRENT_SOURCE_DIR}/content")
