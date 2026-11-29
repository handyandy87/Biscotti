# slim_rpx(<target>) runs slim-rpx.py on the target's RPX after wut_create_rpx and before wut_create_wuhb,
# so the wuhb packs the slimmed file. The file elf2rpl wrote stays beside it as <name>.full.rpx.
# SLIM_RPX=OFF leaves the RPX as elf2rpl wrote it. Needs ENGINE_DIR and Python3 found.
option(SLIM_RPX "zero the symbol names in the RPX's .strtab, which takes 5 MB off the file" ON)

function(slim_rpx target)
    if(NOT SLIM_RPX)
        return()
    endif()
    get_target_property(rpx ${target} WUT_RPL)
    if(NOT rpx)
        message(FATAL_ERROR "slim_rpx: ${target} has no RPX, call it after wut_create_rpx")
    endif()
    get_filename_component(dir "${rpx}" DIRECTORY)
    get_filename_component(name "${rpx}" NAME_WE)
    set(full "${dir}/${name}.full.rpx")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy "${rpx}" "${full}"
        COMMAND "${Python3_EXECUTABLE}" "${ENGINE_DIR}/slim-rpx.py" "${full}" "${rpx}"
        BYPRODUCTS "${full}"
        COMMENT "Slimming ${name}.rpx"
        VERBATIM)
endfunction()
