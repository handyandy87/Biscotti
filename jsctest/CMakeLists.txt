# jsctest for the console, linked against the WiiU build of JavaScriptCore and ICU:
#   cmake -S jsctest -B build/jsctest -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/WiiU.cmake
cmake_minimum_required(VERSION 3.20)
project(jsctest C CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../espresso/espresso.cmake")

set(ENGINE_BUILD "${CMAKE_CURRENT_SOURCE_DIR}/../build/jsc-wiiu" CACHE PATH "the WiiU build of WTF and JavaScriptCore")
set(ICU_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../build/icu-wiiu-install" CACHE PATH "the WiiU ICU install")
set(DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/../build/deps-wiiu" CACHE PATH "where deps/build.sh installs, for libwiiucompat")

# The suite goes into the RPX as a string, so the app runs it with nothing on the SD card.
set(SUITE_JS "${CMAKE_CURRENT_SOURCE_DIR}/../bench/suite.js")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SUITE_JS}")
file(READ "${SUITE_JS}" SUITE_SOURCE)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/suite.cpp" "extern const char kSuiteJS[];\nconst char kSuiteJS[] = R\"jsctest_suite(${SUITE_SOURCE})jsctest_suite\";\n")

set(EXCEPTIONS_JS "${CMAKE_CURRENT_SOURCE_DIR}/exceptions.js")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${EXCEPTIONS_JS}")
file(READ "${EXCEPTIONS_JS}" EXCEPTIONS_SOURCE)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/exceptions.cpp" "extern const char kExceptionsJS[];\nconst char kExceptionsJS[] = R\"jsctest_exc(${EXCEPTIONS_SOURCE})jsctest_exc\";\n")

set(MEMORY_STRESS_JS "${CMAKE_CURRENT_SOURCE_DIR}/memorystress.js")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MEMORY_STRESS_JS}")
file(READ "${MEMORY_STRESS_JS}" MEMORY_STRESS_SOURCE)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/memorystress.cpp" "extern const char kMemoryStressJS[];\nconst char kMemoryStressJS[] = R\"jsctest_mem(${MEMORY_STRESS_SOURCE})jsctest_mem\";\n")

# The regexp cases, its runner and the reference results go in the same way.
set(CASES_CPP "${CMAKE_CURRENT_BINARY_DIR}/regexp-compare.cpp")
set(CASES_PARTS "")
foreach(part IN ITEMS "runner.js:kRunnerJS" "regexps.jsonl:kRegexpsJSONL" "reference.txt:kReferenceTXT")
    string(REPLACE ":" ";" part "${part}")
    list(GET part 0 part_file)
    list(GET part 1 part_name)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/regexp/${part_file}")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/regexp/${part_file}" part_text)
    string(APPEND CASES_PARTS "extern const char ${part_name}[];\nconst char ${part_name}[] = R\"jsctest_regexp(${part_text})jsctest_regexp\";\n")
endforeach()
file(WRITE "${CASES_CPP}" "${CASES_PARTS}")

# The JS cases, its runner and the reference results, and the expected values in full for the case
# mode when JSCASES_EXPECTED_TEXT is on.
option(JSCASES_EXPECTED_TEXT "Carry jscases/expected.txt for JSCTEST_JS_CASE" OFF)
set(JSCASES_CPP "${CMAKE_CURRENT_BINARY_DIR}/js-cases.cpp")
include("${CMAKE_CURRENT_SOURCE_DIR}/jscases/embed.cmake")

add_executable(jsctest main.cpp hangwatch.cpp bytecodecache.cpp gcprobe.cpp cachefile.cpp ../browsertest/envfile.cpp "${CMAKE_CURRENT_BINARY_DIR}/suite.cpp" "${CMAKE_CURRENT_BINARY_DIR}/exceptions.cpp" "${CMAKE_CURRENT_BINARY_DIR}/memorystress.cpp" "${CASES_CPP}" "${JSCASES_CPP}")
set_target_properties(jsctest PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(jsctest PRIVATE -O2 -Wall)
target_include_directories(jsctest PRIVATE "${ENGINE_BUILD}/JavaScriptCore/Headers" "${ENGINE_BUILD}/WTF/Headers" "${ICU_PREFIX}/include" ../browsertest "${CMAKE_CURRENT_SOURCE_DIR}")
# bytecodecache.cpp subclasses JSC::StringSourceProvider and gcprobe.cpp JSC::HeapObserver, so they
# are built the way JavaScriptCore is: its private headers, the build's config, C++23, and no RTTI, since the library has no type info
# for the base class to point at.
set_source_files_properties(bytecodecache.cpp gcprobe.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${ENGINE_BUILD};${ENGINE_BUILD}/JavaScriptCore/PrivateHeaders;${ENGINE_BUILD}/WTF/Headers"
    COMPILE_DEFINITIONS "HAVE_CONFIG_H=1;BUILDING_WITH_CMAKE=1;STATICALLY_LINKED_WITH_WTF;STATICALLY_LINKED_WITH_JavaScriptCore;PAS_BMALLOC=1"
    COMPILE_OPTIONS "-std=c++23;-fno-rtti;-fno-exceptions;-fno-strict-aliasing")
# main.cpp's __wrap_abort logs the call stack before wut's abort takes the console down.
target_link_options(jsctest PRIVATE -Wl,--wrap=abort)
# libwiiucompat's __wut_nanosleep replaces wut's; nothing else in jsctest pulls posixcalls.o out of the archive.
target_link_options(jsctest PRIVATE -Wl,--require-defined=__wut_nanosleep)
target_link_libraries(jsctest PRIVATE
    -Wl,--start-group
    "${ENGINE_BUILD}/lib/libJavaScriptCore.a"
    "${ENGINE_BUILD}/lib/libWTF.a"
    "${ICU_PREFIX}/lib/libicui18n.a"
    "${ICU_PREFIX}/lib/libicuuc.a"
    "${ICU_PREFIX}/lib/libicudata.a"
    "${DEPS_PREFIX}/lib/libwiiucompat.a"
    -Wl,--end-group
)

# Run before elf2rpl, and each deletes the ELF when it fails: a section aligned past what the loader
# gives its segment gets the whole RPX refused on the console, and a stwcx. without a dcbst in
# front of it isn't atomic between Espresso's cores.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# check-stwcx.py reads the link's map for the object or archive member each function is from.
target_link_options(jsctest PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/jsctest.map")
add_custom_command(TARGET jsctest POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/check-alignment.py" "$<TARGET_FILE:jsctest>"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-stwcx.py" "$<TARGET_FILE:jsctest>" "${CMAKE_CURRENT_BINARY_DIR}/jsctest.map"
    VERBATIM)

# Prints how much of the loader's 64 MiB code area the app takes, warns past 58 MiB and
# deletes the ELF past 62 MiB.
add_custom_command(TARGET jsctest POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-codearea.py" "$<TARGET_FILE:jsctest>"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../check-malloc-lock.py" "$<TARGET_FILE:jsctest>"
    VERBATIM)

# Deletes the ELF when the watchdog can't find the malloc lock or WTF's stoppedThreadCount, or its
# report path calls something that could take a lock or allocate.
add_custom_command(TARGET jsctest POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "OBJDUMP=${CMAKE_OBJDUMP}" "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/check-watchdog.py" "$<TARGET_FILE:jsctest>"
    VERBATIM)
wut_create_rpx(jsctest)
wut_create_wuhb(jsctest NAME "JSC test" SHORTNAME "JSC test")
