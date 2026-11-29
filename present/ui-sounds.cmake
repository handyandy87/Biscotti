# The framework's UI sounds for an app's target: AppSounds and its bank, the native assets loader
# that reads the console browser's sound archive, and libmocha, which TitleFiles opens the title
# with. include() it from the app's CMakeLists.txt, then add_ui_sounds(<target>). The bank's files
# are the core's audio component's, listed in core.cmake.
include("${CMAKE_CURRENT_LIST_DIR}/../core.cmake")

function(add_ui_sounds target)
    set(PRESENT "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    target_sources(${target} PRIVATE "${PRESENT}/AppSounds.cpp" ${BISCOTTI_CORE_SOUND_BANK_SOURCES})
    _biscotti_core_source_properties()
    target_link_libraries(${target} PRIVATE "${DEVKITPRO}/wut/usr/lib/libmocha.a")
endfunction()
