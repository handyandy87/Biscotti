# posixprobe for the console: wut and libwiiucompat, nothing else.
#   cmake -S posixprobe -B build/posixprobe -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/WiiU.cmake
cmake_minimum_required(VERSION 3.20)
project(posixprobe C CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../espresso/espresso.cmake")

set(DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../build/deps-wiiu" CACHE PATH "where deps/build.sh installs")
set(ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/..")

include("${CMAKE_CURRENT_SOURCE_DIR}/LinkTable.cmake")
posixprobe_link_table(LINK_TABLE)

add_executable(posixprobe main.cpp Rows.cpp "${LINK_TABLE}")
set_target_properties(posixprobe PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(posixprobe PRIVATE -O2 -Wall)
target_link_libraries(posixprobe PRIVATE -Wl,--start-group "${DEPS_PREFIX}/lib/libwiiucompat.a" -Wl,--end-group m)

# The link holds the compat files that wut's own definitions don't already cover: files, clock,
# thread keys and getentropy come in with it.
target_link_options(posixprobe PRIVATE -Wl,--require-defined=getentropy)

# The loader refuses the whole RPX with error 160-2203 when a section asks for more alignment than
# it gives, and a stwcx. without a dcbst in front of it isn't atomic between Espresso's cores, so
# the checks delete the ELF instead.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
target_link_options(posixprobe PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/posixprobe.map")
add_custom_command(TARGET posixprobe POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../jsctest/check-alignment.py" "$<TARGET_FILE:posixprobe>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-stwcx.py" "$<TARGET_FILE:posixprobe>" "${CMAKE_CURRENT_BINARY_DIR}/posixprobe.map"
    VERBATIM)

# A native app: its type's ceiling, and no WebKit, WebCore, JSC or WTF symbol in it.
set(CODEAREA_TYPE native)
add_custom_command(TARGET posixprobe POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${ENGINE_DIR}/check-codearea.py" "$<TARGET_FILE:posixprobe>" --type "${CODEAREA_TYPE}"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${ENGINE_DIR}/check-malloc-lock.py" "$<TARGET_FILE:posixprobe>"
    COMMAND "${Python3_EXECUTABLE}" "${ENGINE_DIR}/check-no-webkit.py" "$<TARGET_FILE:posixprobe>"
    VERBATIM)

wut_create_rpx(posixprobe)
wut_create_wuhb(posixprobe NAME "POSIX probe" SHORTNAME "POSIX probe")
