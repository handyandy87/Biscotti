# Top level for the engine builds, in place of webkitty's own, which is wired to the MorphOS
# toolchain. It builds whatever PORT says: JSCOnly for the Mac baseline, WiiU for the console.
cmake_minimum_required(VERSION 3.20)
project(WebKit C CXX)

set(CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/Source/cmake")
include(WebKitCommon)

add_subdirectory(Source)

PRINT_WEBKIT_OPTIONS()
