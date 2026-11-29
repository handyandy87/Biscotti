# biscottiplayer: the Biscotti core's media player sample, a native app with no WebKit: the app,
# audio,
#   draw2d, input, media, net and screen components.
#   cmake -S samples/biscottiplayer -B build/biscottiplayer -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/WiiU.cmake
cmake_minimum_required(VERSION 3.20)
project(biscottiplayer C CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../../espresso/espresso.cmake")

set(DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../../build/deps-wiiu" CACHE PATH "where deps/build.sh installs")
include("${CMAKE_CURRENT_SOURCE_DIR}/../../core.cmake")

add_executable(biscottiplayer main.cpp)
set_target_properties(biscottiplayer PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(biscottiplayer PRIVATE -O2 -Wall)
add_biscotti_core(biscottiplayer COMPONENTS app audio draw2d input media net screen)

# The loader refuses the whole RPX with error 160-2203 when a section asks for more alignment than
# it gives, and a stwcx. without a dcbst in front of it isn't atomic between Espresso's cores, so
# the checks delete the ELF instead.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# check-stwcx.py reads the link's map for the object or archive member each function is from.
target_link_options(biscottiplayer PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/biscottiplayer.map")
add_custom_command(TARGET biscottiplayer POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../jsctest/check-alignment.py" "$<TARGET_FILE:biscottiplayer>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-stwcx.py" "$<TARGET_FILE:biscottiplayer>" "${CMAKE_CURRENT_BINARY_DIR}/biscottiplayer.map"
    VERBATIM)

# Prints how much of the loader's 64 MiB code area the app takes, warns past 58 MiB and
# deletes the ELF past 62 MiB.
add_custom_command(TARGET biscottiplayer POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-codearea.py" "$<TARGET_FILE:biscottiplayer>"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-malloc-lock.py" "$<TARGET_FILE:biscottiplayer>"
    VERBATIM)
set(CODEAREA_TYPE native)
biscotti_native_checks(biscottiplayer)

wut_create_rpx(biscottiplayer)
wut_create_wuhb(biscottiplayer NAME "Biscottiplayer" SHORTNAME "Biscottiplayer")
