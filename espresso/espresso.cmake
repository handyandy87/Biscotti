# Included by every app the engine builds, before its targets: GCC assembles through the as in
# this folder, which puts a dcbst in front of each stwcx. so atomics hold between Espresso's cores.
add_compile_options(-B${CMAKE_CURRENT_LIST_DIR}/)

# Strict alignment for the app's own code too: a float or double load or store at an address that
# isn't a multiple of its size stops the app, and GCC folds a memcpy out of a byte buffer into one
# without this.
add_compile_options(-mstrict-align)

# No unwind tables in the app's own code either, as in the engine. UNWIND_TABLES=1 in the
# environment at the first configure, or -DESPRESSO_UNWIND_TABLES=ON, keeps them.
if(DEFINED ENV{UNWIND_TABLES})
    set(unwind_default "$ENV{UNWIND_TABLES}")
else()
    set(unwind_default OFF)
endif()
option(ESPRESSO_UNWIND_TABLES "keep unwind tables in the app's own code" ${unwind_default})
if(NOT ESPRESSO_UNWIND_TABLES)
    add_compile_options(-fno-asynchronous-unwind-tables -fno-unwind-tables)
endif()

# The link drops the branch relocations that point back into their own section
# (drop-branch-relocs.py), before any check or elf2rpl reads the ELF: the loader would only rewrite
# what the linker already wrote, after inflating them in its code area. BRANCH_RELOCS=1 in the
# environment at the first configure, or -DESPRESSO_BRANCH_RELOCS=ON, keeps them, and then no
# per-app code area budget applies, only check-codearea's own limits.
if(DEFINED ENV{BRANCH_RELOCS})
    set(branch_default "$ENV{BRANCH_RELOCS}")
else()
    set(branch_default OFF)
endif()
option(ESPRESSO_BRANCH_RELOCS "keep the branch relocations inside each code section" ${branch_default})
if(NOT ESPRESSO_BRANCH_RELOCS)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    foreach(lang C CXX)
        set(CMAKE_${lang}_LINK_EXECUTABLE
            "${CMAKE_${lang}_LINK_EXECUTABLE} && \"${Python3_EXECUTABLE}\" \"${CMAKE_CURRENT_LIST_DIR}/../drop-branch-relocs.py\" <TARGET>")
    endforeach()
endif()

# Every app gets launchtime.c, which logs a "launch:" line with how long wut's init and the static
# constructors took. LAUNCH_TIMES=0 in the environment at the first configure, or
# -DESPRESSO_LAUNCH_TIMES=OFF, leaves it out.
if(DEFINED ENV{LAUNCH_TIMES})
    set(launch_default "$ENV{LAUNCH_TIMES}")
else()
    set(launch_default ON)
endif()
option(ESPRESSO_LAUNCH_TIMES "log how long each app takes from its entry to main" ${launch_default})
set(ESPRESSO_LAUNCH_TIME_SOURCE "${CMAKE_CURRENT_LIST_DIR}/launchtime.c")

# Every app links with crt-order.ld as its section order, and relinks when it changes.
set(ESPRESSO_LINK_ORDER "${CMAKE_CURRENT_LIST_DIR}/../crt-order.ld")
add_link_options("-Wl,--section-ordering-file=${ESPRESSO_LINK_ORDER}")
function(espresso_link_depends)
    get_property(targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS targets)
        get_target_property(type ${target} TYPE)
        if(type STREQUAL "EXECUTABLE")
            set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${ESPRESSO_LINK_ORDER}")
            if(ESPRESSO_LAUNCH_TIMES)
                target_sources(${target} PRIVATE "${ESPRESSO_LAUNCH_TIME_SOURCE}")
                target_link_options(${target} PRIVATE -Wl,--wrap=__init_wut -Wl,--wrap=__eabi)
            endif()
        endif()
    endforeach()
endfunction()
cmake_language(DEFER CALL espresso_link_depends)
