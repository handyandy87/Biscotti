# coresample: a native app on the Biscotti core's app and screen components, with no WebKit.
#   cmake -S samples/coresample -B build/coresample -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/WiiU.cmake
cmake_minimum_required(VERSION 3.20)
project(coresample C CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../../espresso/espresso.cmake")

set(DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../../build/deps-wiiu" CACHE PATH "where deps/build.sh installs")
include("${CMAKE_CURRENT_SOURCE_DIR}/../../core.cmake")

add_executable(coresample main.cpp)
set_target_properties(coresample PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(coresample PRIVATE -O2 -Wall)
add_biscotti_core(coresample COMPONENTS app screen)

# The loader refuses the whole RPX with error 160-2203 when a section asks for more alignment than
# it gives, and a stwcx. without a dcbst in front of it isn't atomic between Espresso's cores, so
# the checks delete the ELF instead.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# check-stwcx.py reads the link's map for the object or archive member each function is from.
target_link_options(coresample PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/coresample.map")
add_custom_command(TARGET coresample POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../jsctest/check-alignment.py" "$<TARGET_FILE:coresample>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-stwcx.py" "$<TARGET_FILE:coresample>" "${CMAKE_CURRENT_BINARY_DIR}/coresample.map"
    VERBATIM)

# Prints how much of the loader's 64 MiB code area the app takes, warns past 58 MiB and
# deletes the ELF past 62 MiB.
add_custom_command(TARGET coresample POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-codearea.py" "$<TARGET_FILE:coresample>"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../check-malloc-lock.py" "$<TARGET_FILE:coresample>"
    VERBATIM)
set(CODEAREA_TYPE native)
biscotti_native_checks(coresample)

wut_create_rpx(coresample)
wut_create_wuhb(coresample NAME "Core sample" SHORTNAME "Core sample")
