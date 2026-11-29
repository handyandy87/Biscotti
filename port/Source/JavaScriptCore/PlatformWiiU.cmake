# No inspector and no GLib. The regexp JIT, and the baseline JIT in a JSC_JIT=1 build, allocate from
# the codegen area.

list(APPEND JavaScriptCore_SOURCES jit/ExecutableAllocatorWiiU.cpp)

# libwiiucompat's header, which WTF finds first, for the app log the tier line goes to.
list(APPEND JavaScriptCore_PRIVATE_INCLUDE_DIRECTORIES ${WIIUCOMPAT_INCLUDE_DIR})

# Strict alignment, like WebCore: Espresso stops the app on a float or double load or store at an
# address that isn't a multiple of its size, and GCC otherwise folds a memcpy of one out of a byte
# buffer into exactly that, the way a DataView read could. The interpreter loads its operands
# through typed pointers, which this doesn't change.
list(APPEND JavaScriptCore_COMPILE_OPTIONS -mstrict-align)

# A directory's unified bundles are named after the SHA-1 of its name and only exist once this
# file has been read, so the globs wait for the end of the directory.
function(WIIU_BUNDLES_FOR_SIZE _dir)
    string(SHA1 _hash "${_dir}")
    string(SUBSTRING "${_hash}" 0 8 _hash)
    file(GLOB _bundles "${JavaScriptCore_DERIVED_SOURCES_DIR}/unified-sources/UnifiedSource-${_hash}-*.cpp")
    if (NOT _bundles)
        message(FATAL_ERROR "no unified bundles for ${_dir}/ to build for size")
    endif ()
    set_source_files_properties(${_bundles} PROPERTIES COMPILE_OPTIONS -Os)
endfunction()

# The bundle that holds nothing but _file, a derived source with no directory of its own.
function(WIIU_BUNDLE_HOLDING_FOR_SIZE _file)
    file(GLOB _bundles "${JavaScriptCore_DERIVED_SOURCES_DIR}/unified-sources/UnifiedSource-*.cpp")
    foreach (_bundle IN LISTS _bundles)
        file(STRINGS "${_bundle}" _includes REGEX "^#include ")
        if (_includes STREQUAL "#include \"${_file}\"")
            set_source_files_properties(${_bundle} PROPERTIES COMPILE_OPTIONS -Os)
            return()
        endif ()
    endforeach ()
    message(FATAL_ERROR "no unified bundle holding just ${_file} to build for size")
endfunction()

# With the baseline JIT in, jit/ is built for size, which takes about a third off its 1.9 MiB of
# code area. Most of it runs while a function compiles, the rest as slow paths behind compiled
# code. With the DFG in, dfg/ is built for size the same way, along with the SpeculativeJIT files
# it keeps out of its bundles.
if (ENABLE_JIT)
    cmake_language(DEFER CALL WIIU_BUNDLES_FOR_SIZE jit)
    if (ENABLE_DFG_JIT)
        cmake_language(DEFER CALL WIIU_BUNDLES_FOR_SIZE dfg)
        set_source_files_properties(dfg/DFGSpeculativeJIT.cpp dfg/DFGSpeculativeJIT32_64.cpp PROPERTIES COMPILE_OPTIONS -Os)
    endif ()
endif ()

# WIIU_JSC_COLD_OS builds the directories no frame or page load runs through for size: inspector/
# (console messages and their call stacks, the agents nobody connects to), tools/, debugger/,
# profiler/, disassembler/ and the bytecode dumper. That takes about 0.3 MiB off the code area.
# API/ stays at -O2 since the GamePad binding calls into it on every input event.
option(WIIU_JSC_COLD_OS "Build JavaScriptCore's cold directories with -Os" ON)
if (WIIU_JSC_COLD_OS)
    foreach (_dir inspector tools debugger profiler disassembler)
        cmake_language(EVAL CODE "cmake_language(DEFER CALL WIIU_BUNDLES_FOR_SIZE ${_dir})")
    endforeach ()
    cmake_language(DEFER CALL WIIU_BUNDLE_HOLDING_FOR_SIZE BytecodeDumperGenerated.cpp)
    message(STATUS "JSC cold directories at -Os: inspector tools debugger profiler disassembler, bytecode dumper")
endif ()

# WebPage.cpp prints the regexp totals. MacroAssembler.h, which WebCore includes, pulls in the
# PowerPC assembler headers.
list(APPEND JavaScriptCore_PRIVATE_FRAMEWORK_HEADERS
    assembler/MacroAssemblerPPC.h
    assembler/PPCAssembler.h
    assembler/PPCRegisters.h
    runtime/RegExpProfile.h
    runtime/RegExpJITWiiU.h
    runtime/RegExpProfileStats.h
)
