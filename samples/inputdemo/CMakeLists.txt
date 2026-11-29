# inputdemo: Biscotti::Input's sample, a native app on the Biscotti core's app, input, screen and
# draw2d components, with no WebKit.
#   cmake -S samples/inputdemo -B build/inputdemo -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/WiiU.cmake
cmake_minimum_required(VERSION 3.20)
project(inputdemo C CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../../espresso/espresso.cmake")

set(DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../../build/deps-wiiu" CACHE PATH "where deps/build.sh installs")
include("${CMAKE_CURRENT_SOURCE_DIR}/../../core.cmake")

add_executable(inputdemo main.cpp)
set_target_properties(inputdemo PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(inputdemo PRIVATE -O2 -Wall)
add_biscotti_core(inputdemo COMPONENTS app input screen draw2d)

# The loader refuses the whole RPX with error 160-2203 when a section asks for more alignment than
# it gives, and a stwcx. without a dcbst in front of it isn't atomic between Espresso's cores, so
# the checks delete the ELF instead.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# check-stwcx.py reads the link's map for the object or archive member each function is from.
target_link_options(inputdemo PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/inputdemo.map")
add_custom_command(TARGET inputdemo POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../jsctest/check-alignment.py" "$<TARGET_FILE:inputdemo>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-stwcx.py" "$<TARGET_FILE:inputdemo>" "${CMAKE_CURRENT_BINARY_DIR}/inputdemo.map"
    VERBATIM)

# Prints how much of the loader's 64 MiB code area the app takes, warns past 58 MiB and
# deletes the ELF past 62 MiB.
add_custom_command(TARGET inputdemo POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-codearea.py" "$<TARGET_FILE:inputdemo>"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-malloc-lock.py" "$<TARGET_FILE:inputdemo>"
    VERBATIM)
set(CODEAREA_TYPE native)
biscotti_native_checks(inputdemo)

wut_create_rpx(inputdemo)
wut_create_wuhb(inputdemo NAME "Input Demo" SHORTNAME "Input Demo")
