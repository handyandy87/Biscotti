# posixprobe_link_table(<var>): writes LinkTable.c in the current binary folder and sets <var> to its
# path. Rows.cpp's link rows read it. Needs DEPS_PREFIX. posixprobe and the test client both use it.
#
# Whether the link has each call in calls.txt. A weak reference wouldn't do: it pulls nothing out of an
# archive, so a call that libwiiucompat has would read as missing. Each name gets a program that
# refers to it strongly, linked the way the app is.
set(POSIXPROBE_DIR "${CMAKE_CURRENT_LIST_DIR}")

function(posixprobe_link_table out)
    file(STRINGS "${POSIXPROBE_DIR}/calls.txt" CALLS REGEX "^[a-z]")
    set(path "${CMAKE_CURRENT_BINARY_DIR}/LinkTable.c")
    set(table "struct LinkEntry { const char* name; const void* present; };\nconst struct LinkEntry posixprobeLinkTable[] = {\n")
    foreach(call IN LISTS CALLS)
        set(source "${CMAKE_CURRENT_BINARY_DIR}/linkprobe/${call}.c")
        file(WRITE "${source}" "extern void ${call}();\nint main(void) { void (*volatile p)() = ${call}; return p != 0; }\n")
        unset(LINKS_${call} CACHE)
        try_compile(LINKS_${call} "${CMAKE_CURRENT_BINARY_DIR}/linkprobe/${call}" SOURCES "${source}"
            LINK_LIBRARIES -Wl,--start-group "${DEPS_PREFIX}/lib/libwiiucompat.a" -Wl,--end-group m)
        if(LINKS_${call})
            string(APPEND table "    { \"${call}\", (const void*)1 },\n")
        else()
            string(APPEND table "    { \"${call}\", 0 },\n")
        endif()
    endforeach()
    string(APPEND table "    { 0, 0 }\n};\n")
    file(WRITE "${path}" "${table}")
    set(${out} "${path}" PARENT_SCOPE)
endfunction()
