# nn_olv.rpl as a launch import for an app that posts to Miiverse. biscotti_olv_import(<target>)
# adds OlvImport.cpp, whose reference to wut's nn::olv::Initialize stub keeps the RPX's import, so
# the loader brings the library in before main and a revival's start-up patch covers it. A
# post-build check-olv-import.py run deletes the ELF when the import isn't what the build asked for.
# An import the loader can't resolve stops the app from launching, so only apps that post call it.
# -DBISCOTTI_OLV_IMPORT=OFF builds such an app without it, and the check then wants no import.
option(BISCOTTI_OLV_IMPORT "link nn_olv.rpl as a launch import in an app that calls biscotti_olv_import" ON)

function(biscotti_olv_import target)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    if(BISCOTTI_OLV_IMPORT)
        target_sources(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/OlvImport.cpp")
        set(want import)
    else()
        set(want none)
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/check-olv-import.py"
            --want ${want} "$<TARGET_FILE:${target}>"
        VERBATIM)
endfunction()

# The app's own 64-bit title id and 32-bit meta.xml olv_accesskey, for an app that asks for them:
# biscotti_community_title(<target> TITLE_ID <16 hex digits> ACCESS_KEY <8 hex digits>). HOME's
# Miiverse button and nn_olv read the running title's pair from the system, so this only declares
# what the build expects. The target gets BISCOTTI_COMMUNITY_TITLE_ID and
# BISCOTTI_COMMUNITY_ACCESS_KEY, which CommunityPlatform.h's declaredTitle() compares against the
# running title, and the build folder gets <target>-olv-title.xml with the two meta.xml fields for
# the tool that writes the title's meta.xml. Nothing else in the meta comes from here.
function(biscotti_community_title target)
    cmake_parse_arguments(PARSE_ARGV 1 TITLE "" "TITLE_ID;ACCESS_KEY" "")
    string(LENGTH "${TITLE_TITLE_ID}" title_length)
    string(LENGTH "${TITLE_ACCESS_KEY}" key_length)
    if(NOT TITLE_TITLE_ID MATCHES "^[0-9A-Fa-f]+$" OR NOT title_length EQUAL 16)
        message(FATAL_ERROR "biscotti_community_title(${target}): TITLE_ID wants 16 hex digits")
    endif()
    if(NOT TITLE_ACCESS_KEY MATCHES "^[0-9A-Fa-f]+$" OR NOT key_length EQUAL 8 OR TITLE_ACCESS_KEY MATCHES "^0+$")
        message(FATAL_ERROR "biscotti_community_title(${target}): ACCESS_KEY wants 8 hex digits, not all zero")
    endif()
    string(TOUPPER "${TITLE_TITLE_ID}" title_id)
    math(EXPR access_key "0x${TITLE_ACCESS_KEY}" OUTPUT_FORMAT DECIMAL)
    target_compile_definitions(${target} PRIVATE
        BISCOTTI_COMMUNITY_TITLE_ID=0x${title_id}ull
        BISCOTTI_COMMUNITY_ACCESS_KEY=0x${TITLE_ACCESS_KEY}u)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${target}-olv-title.xml"
        "  <title_id type=\"hexBinary\" length=\"8\">${title_id}</title_id>\n"
        "  <olv_accesskey type=\"unsignedInt\" length=\"4\">${access_key}</olv_accesskey>\n")
endfunction()
