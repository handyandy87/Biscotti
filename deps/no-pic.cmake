# devkitPro's own rule overrides, then no position-independent code. The Cafe OS loader takes no
# GOT or PLT relocations, and libwebp and libxml2 turn PIC on for their targets themselves, so the
# flag itself goes. The assembler is espresso/as and alignment is strict, as for everything else
# build.sh compiles.
include("$ENV{DEVKITPRO}/cmake/dkp-rule-overrides.cmake")

foreach(lang IN ITEMS C CXX)
    set(CMAKE_${lang}_COMPILE_OPTIONS_PIC "")
    set(CMAKE_${lang}_COMPILE_OPTIONS_PIE "")
    string(APPEND CMAKE_${lang}_FLAGS_INIT " -B${CMAKE_CURRENT_LIST_DIR}/../espresso/ -mstrict-align")
endforeach()
