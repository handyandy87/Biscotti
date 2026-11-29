# ffmpeg_set(<target> <set>) adds the codec lists of a named FFmpeg set as objects, which link ahead of the FFmpeg libs, so
# the linker takes allcodecs, parsers and allformats from there and drops the codecs the set leaves
# out. After the link it checks the ELF's ff_*_decoder, ff_*_demuxer and ff_*_parser symbols against
# the set's line in deps/ffmpeg-sets.txt. Call it after check-codearea's step so a failed check
# there stops first. CODEAREA_BUDGET_MIB, if set before the call, is passed to check-codearea,
# unless ESPRESSO_BRANCH_RELOCS keeps the branch relocations the budgets are measured without.
# CODEAREA_JIT_BUDGET_MIB takes its place when ENGINE_BUILD is a JSC_JIT=1 build, which has the
# baseline JIT in, and CODEAREA_DFG_BUDGET_MIB when it's a JSC_DFG=1 build, which has the DFG too.
#
# CODEAREA_TYPE (native, web or engine, from app-types.txt) adds that type's ceiling to the check, and
# a native app also runs check-no-webkit.py, which fails the link when WebKit or JSC is in it.
#
#   set(CODEAREA_TYPE web)
#   set(CODEAREA_BUDGET_MIB 54.5)
#   set(CODEAREA_JIT_BUDGET_MIB 55.9)
#   ffmpeg_set(TwitchTV web)
#
# Needs DEPS_PREFIX (the deps prefix) and ENGINE_DIR, and Python3 found.
function(ffmpeg_set target set)
    set(dir "${DEPS_PREFIX}/lib/ffmpeg-sets/${set}")
    foreach(object allcodecs parsers allformats)
        if(NOT EXISTS "${dir}/${object}.o")
            message(FATAL_ERROR "ffmpeg_set: ${dir}/${object}.o isn't there, rebuild the deps")
        endif()
    endforeach()
    target_sources(${target} PRIVATE
        "${dir}/allcodecs.o" "${dir}/parsers.o" "${dir}/allformats.o")
    set_property(TARGET ${target} PROPERTY FFMPEG_SET "${set}")
    set(budget "${CODEAREA_BUDGET_MIB}")
    set(flavor base)
    if(DEFINED CODEAREA_JIT_BUDGET_MIB AND DEFINED ENGINE_BUILD AND EXISTS "${ENGINE_BUILD}/cmakeconfig.h")
        file(STRINGS "${ENGINE_BUILD}/cmakeconfig.h" jit REGEX "^#define ENABLE_JIT 1$")
        if(jit)
            set(budget "${CODEAREA_JIT_BUDGET_MIB}")
            set(flavor jit)
        endif()
    endif()
    if(DEFINED CODEAREA_DFG_BUDGET_MIB AND DEFINED ENGINE_BUILD AND EXISTS "${ENGINE_BUILD}/cmakeconfig.h")
        file(STRINGS "${ENGINE_BUILD}/cmakeconfig.h" dfg REGEX "^#define ENABLE_DFG_JIT 1$")
        if(dfg)
            set(budget "${CODEAREA_DFG_BUDGET_MIB}")
            set(flavor dfg)
        endif()
    endif()
    # The budgets count on the OpenSSL and SQLite cuts and on JSC's cold directories at -Os. A build
    # with DEPS_TRIM=0 or JSC_COLD_OS=OFF in the environment at the first configure gets their 0.6
    # and 0.4 MiB back. Budgets have one decimal, so the sum is done in tenths.
    set(slack_tenths 0)
    if("$ENV{DEPS_TRIM}" STREQUAL "0")
        math(EXPR slack_tenths "${slack_tenths} + 6")
    endif()
    if("$ENV{JSC_COLD_OS}" STREQUAL "OFF")
        math(EXPR slack_tenths "${slack_tenths} + 4")
    endif()
    if(NOT budget STREQUAL "")
        string(REPLACE "." "" tenths "${budget}")
        if("$ENV{DEPS_TRIM}" STREQUAL "0")
            math(EXPR tenths "${tenths} + 6")
        endif()
        if("$ENV{JSC_COLD_OS}" STREQUAL "OFF")
            math(EXPR tenths "${tenths} + 4")
        endif()
        string(REGEX REPLACE "([0-9])$" ".\\1" budget "${tenths}")
    endif()
    set(type_args "")
    if(DEFINED CODEAREA_TYPE AND NOT CODEAREA_TYPE STREQUAL "")
        math(EXPR slack_whole "${slack_tenths} / 10")
        math(EXPR slack_frac "${slack_tenths} % 10")
        set(type_args --type "${CODEAREA_TYPE}" --flavor "${flavor}" --slack "${slack_whole}.${slack_frac}")
    endif()
    if((NOT budget STREQUAL "" OR type_args) AND NOT ESPRESSO_BRANCH_RELOCS)
        set(budget_args "")
        if(NOT budget STREQUAL "")
            set(budget_args --budget "${budget}")
        endif()
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${Python3_EXECUTABLE}" "${ENGINE_DIR}/check-codearea.py" "$<TARGET_FILE:${target}>"
                    ${budget_args} ${type_args}
            VERBATIM)
    endif()
    if(CODEAREA_TYPE STREQUAL "native")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${Python3_EXECUTABLE}" "${ENGINE_DIR}/check-no-webkit.py" "$<TARGET_FILE:${target}>"
            VERBATIM)
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${ENGINE_DIR}/check-ffmpeg-set.py"
                "$<TARGET_FILE:${target}>" "${set}"
        VERBATIM)
endfunction()
