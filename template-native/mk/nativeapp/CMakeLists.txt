# A native app on the Biscotti core, with no WebKit. mk/nativeapp.mk runs it with APP_DIR, the app's
# folder, APP_NAME, its TARGET, APP_TITLE, APP_AUTHOR, BISCOTTI_COMPONENTS, ENGINE_DIR and
# DEPS_PREFIX. An app that needs more has two optional files in its folder: app.cmake, read once the
# target exists (more sources, more libraries, or CODEAREA_BUDGET_MIB under the native ceiling), and
# content.cmake, read once data/ and NOTICE are in CONTENT_DIR (more files for the wuhb, or
# APP_ICON, APP_TVSPLASH and APP_DRCSPLASH when the pictures aren't in data/).
cmake_minimum_required(VERSION 3.20)
project(nativeapp C CXX)

foreach(required APP_DIR APP_NAME ENGINE_DIR DEPS_PREFIX)
    if(NOT ${required})
        message(FATAL_ERROR "${required} isn't set; build through the app's Makefile")
    endif()
endforeach()
if(NOT APP_TITLE)
    set(APP_TITLE "${APP_NAME}")
endif()
if(NOT APP_AUTHOR)
    set(APP_AUTHOR "${APP_NAME}")
endif()
if(NOT BISCOTTI_COMPONENTS)
    set(BISCOTTI_COMPONENTS app input screen draw2d)
endif()
# The Makefile passes the components with spaces between them.
separate_arguments(BISCOTTI_COMPONENTS)
# In lowercase, the app's folder on the SD card, sd:/wiiu/<name>, and its log lines' prefix.
string(TOLOWER "${APP_NAME}" APP_FOLDER)
if(NOT EXISTS "${DEPS_PREFIX}/lib/libwiiucompat.a")
    message(FATAL_ERROR "no core libraries in ${DEPS_PREFIX}; make deps builds them")
endif()

# Before the target, so the app's own sources assemble through espresso/as like the core's.
include("${ENGINE_DIR}/espresso/espresso.cmake")
include("${ENGINE_DIR}/core.cmake")
find_package(Python3 REQUIRED COMPONENTS Interpreter)

file(GLOB APP_SOURCES CONFIGURE_DEPENDS "${APP_DIR}/src/*.cpp")
add_executable(${APP_NAME} ${APP_SOURCES})
add_biscotti_core(${APP_NAME} COMPONENTS ${BISCOTTI_COMPONENTS})
set(CODEAREA_TYPE native)
if(EXISTS "${APP_DIR}/app.cmake")
    include("${APP_DIR}/app.cmake")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${APP_DIR}/app.cmake")
endif()
set_target_properties(${APP_NAME} PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(${APP_NAME} PRIVATE -O2 -Wall)
target_compile_definitions(${APP_NAME} PRIVATE "APP_NAME=\"${APP_NAME}\"" "APP_FOLDER=\"${APP_FOLDER}\"")
target_include_directories(${APP_NAME} PRIVATE "${APP_DIR}/src" "${ENGINE_DIR}/deps/compat")
# libwiiucompat's __wrap_abort logs the call stack to the system log and log.txt before wut's abort
# takes the console down.
target_link_options(${APP_NAME} PRIVATE -Wl,--wrap=abort)

# Run before elf2rpl, and each deletes the ELF when it fails: a section aligned past what the loader
# gives its segment gets the whole RPX refused on the console, an __init or __fini that calls
# through a stub inside itself runs its table forever, a stub in front of libgcc's register save
# helpers corrupts the saved CR of every function that calls it, and a stwcx. without a dcbst in
# front of it isn't atomic between Espresso's cores. check-stwcx.py reads the link's map for the
# object or archive member each function is from.
target_link_options(${APP_NAME} PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/${APP_NAME}.map")
add_custom_command(TARGET ${APP_NAME} POST_BUILD
    COMMAND "${Python3_EXECUTABLE}" "${ENGINE_DIR}/jsctest/check-alignment.py" "$<TARGET_FILE:${APP_NAME}>"
    COMMAND "${Python3_EXECUTABLE}" "${ENGINE_DIR}/check-crt-calls.py" "$<TARGET_FILE:${APP_NAME}>"
    COMMAND "${Python3_EXECUTABLE}" "${ENGINE_DIR}/check-savres-calls.py" "$<TARGET_FILE:${APP_NAME}>"
    COMMAND "${Python3_EXECUTABLE}" "${ENGINE_DIR}/check-stwcx.py" "$<TARGET_FILE:${APP_NAME}>" "${CMAKE_CURRENT_BINARY_DIR}/${APP_NAME}.map"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${CMAKE_NM}" "${Python3_EXECUTABLE}" "${ENGINE_DIR}/check-malloc-lock.py" "$<TARGET_FILE:${APP_NAME}>"
    VERBATIM)
# The native code area ceiling from app-types.txt, and no WebKit, JSC or WTF in the link.
biscotti_native_checks(${APP_NAME})

# The app's /vol/content: everything in data/ but the pictures the wuhb packs on its own, and the
# NOTICE.
set(CONTENT_DIR "${CMAKE_CURRENT_BINARY_DIR}/content")
# Everything in it comes from this configure, so it starts empty, and the wuhb never packs a file an
# earlier configure put there.
file(REMOVE_RECURSE "${CONTENT_DIR}")
file(MAKE_DIRECTORY "${CONTENT_DIR}")
file(GLOB_RECURSE DATA_FILES CONFIGURE_DEPENDS RELATIVE "${APP_DIR}/data" "${APP_DIR}/data/*")
list(REMOVE_ITEM DATA_FILES icon.png boot-tv.png boot-drc.png)
foreach(file ${DATA_FILES})
    configure_file("${APP_DIR}/data/${file}" "${CONTENT_DIR}/${file}" COPYONLY)
endforeach()
if(EXISTS "${APP_DIR}/NOTICE")
    configure_file("${APP_DIR}/NOTICE" "${CONTENT_DIR}/NOTICE" COPYONLY)
endif()
if(EXISTS "${APP_DIR}/content.cmake")
    include("${APP_DIR}/content.cmake")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${APP_DIR}/content.cmake")
endif()

wut_create_rpx(${APP_NAME})
# The Menu icon (128x128) and the boot screens (1280x720 for the TV, 854x480 for the GamePad).
foreach(picture ICON:icon TVSPLASH:boot-tv DRCSPLASH:boot-drc)
    string(REPLACE ":" ";" picture "${picture}")
    list(GET picture 0 picture_kind)
    list(GET picture 1 picture_file)
    if(NOT APP_${picture_kind})
        set(APP_${picture_kind} "${APP_DIR}/data/${picture_file}.png")
    endif()
endforeach()
wut_create_wuhb(${APP_NAME} CONTENT "${CONTENT_DIR}" NAME "${APP_TITLE}" SHORTNAME "${APP_TITLE}" AUTHOR "${APP_AUTHOR}"
    ICON "${APP_ICON}" TVSPLASH "${APP_TVSPLASH}" DRCSPLASH "${APP_DRCSPLASH}")
