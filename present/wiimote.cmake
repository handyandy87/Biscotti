# The Wii Remotes and Pro Controllers for an app: AppRemotes on the main thread, RemotesPage on the
# engine thread, the hands and the calibration screen. Needs add_ui_sounds on the same target first,
# for NativeAssets, TitleFiles and libmocha. Heartbeat.cpp's calls do nothing until an app starts it.
function(add_wiimote target)
    set(PRESENT "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    target_sources(${target} PRIVATE
        "${PRESENT}/AppRemotes.cpp"
        "${PRESENT}/WiimoteInput.cpp"
        "${PRESENT}/WiimoteCursorLayer.cpp"
        "${PRESENT}/Heartbeat.cpp")
endfunction()
