# The Biscotti core: the engine's parts that build without WebKit, as one static library per
# component, for a native app. include() it from the app's CMakeLists.txt, then
#
#   add_biscotti_core(<target> COMPONENTS app input audio media net screen draw2d [DEPS <lib>...])
#
# links the components named and the ones they need, each built once per configure as
# biscotticore_<component>, with the components' deps from DEPS_PREFIX (lib<name>.a) and DEPS's
# extra ones in one link group, so archives that call each other resolve. A component's files can
# include any core header; check-core-includes.py fails when one includes Biscotti.h,
# BiscottiInternal.h, BiscottiBrowsing.h or a page binding. Each component's lists below are its
# own: SOURCES are built, HEADERS are the ones the check also reads, NEEDS are the components it
# calls into, DEPS the DEPS_PREFIX libraries and SYSTEM the toolchain's.
#
# Needs DEPS_PREFIX (the deps prefix) for every component but screen.

set(BISCOTTI_CORE_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(BISCOTTI_CORE_COMPONENTS app input audio media net screen draw2d)
set(BISCOTTI_CORE_INCLUDES
    "${BISCOTTI_CORE_DIR}/media"
    "${BISCOTTI_CORE_DIR}/present"
    "${BISCOTTI_CORE_DIR}/port/Source/WebKitLegacy/wiiu")

# app: BiscottiApp's ProcUI loop and what it needs, the log, storage paths, free space, the
# watchdog, the heartbeat, the profiler and libwiiucompat.
set(BISCOTTI_CORE_APP_SOURCES
    "${BISCOTTI_CORE_DIR}/media/ThreadWatch.cpp"
    "${BISCOTTI_CORE_DIR}/present/Heartbeat.cpp"
    "${BISCOTTI_CORE_DIR}/present/profiler.cpp")
set(BISCOTTI_CORE_APP_HEADERS
    "${BISCOTTI_CORE_DIR}/present/BiscottiApp.h"
    "${BISCOTTI_CORE_DIR}/present/BiscottiProfile.h"
    "${BISCOTTI_CORE_DIR}/present/Foreground.h"
    "${BISCOTTI_CORE_DIR}/present/Heartbeat.h"
    "${BISCOTTI_CORE_DIR}/present/HeartbeatBoard.h"
    "${BISCOTTI_CORE_DIR}/present/profiler.h"
    "${BISCOTTI_CORE_DIR}/media/ThreadWatch.h"
    "${BISCOTTI_CORE_DIR}/port/Source/WebKitLegacy/wiiu/BiscottiLog.h"
    "${BISCOTTI_CORE_DIR}/port/Source/WebKitLegacy/wiiu/StoragePaths.h"
    "${BISCOTTI_CORE_DIR}/port/Source/WebKitLegacy/wiiu/VolumeSpace.h")
set(BISCOTTI_CORE_APP_NEEDS)
set(BISCOTTI_CORE_APP_DEPS wiiucompat)
set(BISCOTTI_CORE_APP_SYSTEM m)

# input: Biscotti::Input over the GamePad, Wii Remotes and Pro Controllers and the system keyboard.
# AppRemotes and the *Page.h bindings are the web apps' and stay out. BiscottiInput.cpp takes a
# Biscotti::Screen, which is draw2d's, so draw2d is a need; an app that never makes a
# Biscotti::Input pulls none of it from the archives.
set(BISCOTTI_CORE_INPUT_SOURCES
    "${BISCOTTI_CORE_DIR}/present/BiscottiInput.cpp"
    "${BISCOTTI_CORE_DIR}/present/GamePadInput.cpp"
    "${BISCOTTI_CORE_DIR}/present/WiimoteInput.cpp")
set(BISCOTTI_CORE_INPUT_HEADERS
    "${BISCOTTI_CORE_DIR}/present/BiscottiInput.h"
    "${BISCOTTI_CORE_DIR}/present/BiscottiInputModel.h"
    "${BISCOTTI_CORE_DIR}/present/GamePadGestures.h"
    "${BISCOTTI_CORE_DIR}/present/GamePadInput.h"
    "${BISCOTTI_CORE_DIR}/present/GamePadTouch.h"
    "${BISCOTTI_CORE_DIR}/present/KeyboardFlow.h"
    "${BISCOTTI_CORE_DIR}/present/KeyboardLocale.h"
    "${BISCOTTI_CORE_DIR}/present/KeyboardSwitch.h"
    "${BISCOTTI_CORE_DIR}/present/KeyboardText.h"
    "${BISCOTTI_CORE_DIR}/present/SwkbdKeys.h"
    "${BISCOTTI_CORE_DIR}/present/WiimoteInput.h"
    "${BISCOTTI_CORE_DIR}/present/WiimoteKeyboardSamples.h"
    "${BISCOTTI_CORE_DIR}/present/WiimoteLogic.h"
    "${BISCOTTI_CORE_DIR}/present/WiimoteMaps.h"
    "${BISCOTTI_CORE_DIR}/present/WiimoteReader.h"
    "${BISCOTTI_CORE_DIR}/present/WiimoteRumble.h"
    "${BISCOTTI_CORE_DIR}/present/WiimoteSpeaker.h")
set(BISCOTTI_CORE_INPUT_NEEDS app screen draw2d)
set(BISCOTTI_CORE_INPUT_DEPS)
set(BISCOTTI_CORE_INPUT_SYSTEM)

# audio: Biscotti::Audio over the AX mixer and voices, AAC and FFmpeg audio decoding, audio files,
# and the UI sound bank from the console browser's sound archive. AppSounds is the web apps' binding
# and stays out. AudioFile reads through FfmpegDemuxer, so an app that plays files links media too.
set(BISCOTTI_CORE_AUDIO_SOURCES
    "${BISCOTTI_CORE_DIR}/present/BiscottiAudio.cpp"
    "${BISCOTTI_CORE_DIR}/media/AudioOutput.cpp"
    "${BISCOTTI_CORE_DIR}/media/AacDecoder.cpp"
    "${BISCOTTI_CORE_DIR}/media/AudioDecoder.cpp"
    "${BISCOTTI_CORE_DIR}/media/AudioFile.cpp"
    "${BISCOTTI_CORE_DIR}/media/audio/HoldTrace.cpp"
    "${BISCOTTI_CORE_DIR}/media/audio/Layout.cpp"
    "${BISCOTTI_CORE_DIR}/media/audio/Loudness.cpp"
    "${BISCOTTI_CORE_DIR}/media/audio/Output.cpp"
    "${BISCOTTI_CORE_DIR}/media/audio/Voices.cpp"
    "${BISCOTTI_CORE_DIR}/media/audio/Wav.cpp")
set(BISCOTTI_CORE_SOUND_BANK_SOURCES
    "${BISCOTTI_CORE_DIR}/present/UiSoundBank.cpp"
    "${BISCOTTI_CORE_DIR}/present/NativeAssets.cpp"
    "${BISCOTTI_CORE_DIR}/present/AssetPack.cpp"
    "${BISCOTTI_CORE_DIR}/present/SoundArchive.cpp"
    "${BISCOTTI_CORE_DIR}/present/TitleFiles.cpp")
list(APPEND BISCOTTI_CORE_AUDIO_SOURCES ${BISCOTTI_CORE_SOUND_BANK_SOURCES})
set(BISCOTTI_CORE_AUDIO_HEADERS
    "${BISCOTTI_CORE_DIR}/present/BiscottiAudio.h"
    "${BISCOTTI_CORE_DIR}/present/BiscottiAudioModel.h"
    "${BISCOTTI_CORE_DIR}/media/AudioOutput.h"
    "${BISCOTTI_CORE_DIR}/media/AacDecoder.h"
    "${BISCOTTI_CORE_DIR}/media/AudioDecoder.h"
    "${BISCOTTI_CORE_DIR}/media/AudioFile.h"
    "${BISCOTTI_CORE_DIR}/media/audio/Output.h"
    "${BISCOTTI_CORE_DIR}/media/audio/Voices.h"
    "${BISCOTTI_CORE_DIR}/media/audio/Wav.h"
    "${BISCOTTI_CORE_DIR}/present/UiSoundBank.h"
    "${BISCOTTI_CORE_DIR}/present/NativeAssets.h"
    "${BISCOTTI_CORE_DIR}/present/SoundArchive.h"
    "${BISCOTTI_CORE_DIR}/present/TitleFiles.h")
set(BISCOTTI_CORE_AUDIO_NEEDS app)
set(BISCOTTI_CORE_AUDIO_DEPS avcodec swresample avutil)
set(BISCOTTI_CORE_AUDIO_SYSTEM "${DEVKITPRO}/wut/usr/lib/libmocha.a" "${DEVKITPRO}/portlibs/ppc/lib/libz.a")

# media: demuxers, H.264 and MPEG-2 parsing, the hardware decoder and moonlight's presenter,
# software video, and StreamPlayer with the HLS and caption code it plays through.
set(BISCOTTI_CORE_MEDIA_SOURCES
    "${BISCOTTI_CORE_DIR}/media/FfmpegDemuxer.cpp"
    "${BISCOTTI_CORE_DIR}/media/Fmp4Demuxer.cpp"
    "${BISCOTTI_CORE_DIR}/media/TsDemuxer.cpp"
    "${BISCOTTI_CORE_DIR}/media/H264.cpp"
    "${BISCOTTI_CORE_DIR}/media/Mpeg2.cpp"
    "${BISCOTTI_CORE_DIR}/media/HardwareH264.cpp"
    "${BISCOTTI_CORE_DIR}/media/SoftwareVideo.cpp"
    "${BISCOTTI_CORE_DIR}/media/StreamPlayer.cpp"
    "${BISCOTTI_CORE_DIR}/media/Hls.cpp"
    "${BISCOTTI_CORE_DIR}/media/HlsStream.cpp"
    "${BISCOTTI_CORE_DIR}/media/Cea608.cpp"
    "${BISCOTTI_CORE_DIR}/media/VodReader.cpp"
    "${BISCOTTI_CORE_DIR}/media/FfmpegVideo.cpp"
    "${BISCOTTI_CORE_DIR}/media/BiscottiMedia.cpp"
    "${BISCOTTI_CORE_DIR}/media/moonlight/decode.c"
    "${BISCOTTI_CORE_DIR}/media/moonlight/present.c")
set(BISCOTTI_CORE_MEDIA_HEADERS
    "${BISCOTTI_CORE_DIR}/media/BiscottiMedia.h"
    "${BISCOTTI_CORE_DIR}/media/LeaseVideo.h"
    "${BISCOTTI_CORE_DIR}/media/BigEndian.h"
    "${BISCOTTI_CORE_DIR}/media/Demuxer.h"
    "${BISCOTTI_CORE_DIR}/media/FfmpegDemuxer.h"
    "${BISCOTTI_CORE_DIR}/media/Fmp4Demuxer.h"
    "${BISCOTTI_CORE_DIR}/media/TsDemuxer.h"
    "${BISCOTTI_CORE_DIR}/media/H264.h"
    "${BISCOTTI_CORE_DIR}/media/Mpeg2.h"
    "${BISCOTTI_CORE_DIR}/media/HardwareH264.h"
    "${BISCOTTI_CORE_DIR}/media/SoftwareVideo.h"
    "${BISCOTTI_CORE_DIR}/media/StreamPlayer.h"
    "${BISCOTTI_CORE_DIR}/media/UrlLog.h"
    "${BISCOTTI_CORE_DIR}/media/Backend.h"
    "${BISCOTTI_CORE_DIR}/media/PlayerHealth.h"
    "${BISCOTTI_CORE_DIR}/port/Source/WebKitLegacy/wiiu/BiscottiPlayer.h"
    "${BISCOTTI_CORE_DIR}/port/Source/WebKitLegacy/wiiu/BiscottiPlayerHealth.h")
set(BISCOTTI_CORE_MEDIA_NEEDS app audio net)
set(BISCOTTI_CORE_MEDIA_DEPS avformat avcodec swresample avutil)
set(BISCOTTI_CORE_MEDIA_SYSTEM)

# net: curl fetchers with the console's socket setup, retry and throughput helpers, and UDP
# discovery.
set(BISCOTTI_CORE_NET_SOURCES
    "${BISCOTTI_CORE_DIR}/media/CurlFetcher.cpp"
    "${BISCOTTI_CORE_DIR}/media/CurlRangeFetcher.cpp"
    "${BISCOTTI_CORE_DIR}/media/BiscottiNet.cpp"
    "${BISCOTTI_CORE_DIR}/port/Source/WebKitLegacy/wiiu/Discovery.cpp")
set(BISCOTTI_CORE_NET_HEADERS
    "${BISCOTTI_CORE_DIR}/media/ConsoleProxy.h"
    "${BISCOTTI_CORE_DIR}/media/BiscottiNet.h"
    "${BISCOTTI_CORE_DIR}/media/CurlFetcher.h"
    "${BISCOTTI_CORE_DIR}/media/CurlRangeFetcher.h"
    "${BISCOTTI_CORE_DIR}/media/Fetcher.h"
    "${BISCOTTI_CORE_DIR}/media/Retry.h"
    "${BISCOTTI_CORE_DIR}/media/Throughput.h"
    "${BISCOTTI_CORE_DIR}/port/Source/WebKitLegacy/wiiu/Discovery.h")
set(BISCOTTI_CORE_NET_NEEDS app)
set(BISCOTTI_CORE_NET_DEPS curl nghttp2 ssl crypto psl brotlidec brotlicommon)
set(BISCOTTI_CORE_NET_SYSTEM "${DEVKITPRO}/portlibs/ppc/lib/libz.a")

# screen: the TV and GamePad surfaces, YUV conversion, the test pattern and the screen's shaders.
set(BISCOTTI_CORE_SCREEN_SOURCES
    "${BISCOTTI_CORE_DIR}/present/Screen.cpp")
set(BISCOTTI_CORE_SCREEN_HEADERS
    "${BISCOTTI_CORE_DIR}/present/Screen.h"
    "${BISCOTTI_CORE_DIR}/present/Yuv.h"
    "${BISCOTTI_CORE_DIR}/present/LayerPattern.h"
    "${BISCOTTI_CORE_DIR}/present/IdleFrames.h"
    "${BISCOTTI_CORE_DIR}/present/shaders/layer.h"
    "${BISCOTTI_CORE_DIR}/present/shaders/nv12.h"
    "${BISCOTTI_CORE_DIR}/present/shaders/nv12down.h"
    "${BISCOTTI_CORE_DIR}/present/shaders/quad.h"
    "${BISCOTTI_CORE_DIR}/present/shaders/yuv420p.h")
set(BISCOTTI_CORE_SCREEN_NEEDS)
set(BISCOTTI_CORE_SCREEN_DEPS)
set(BISCOTTI_CORE_SCREEN_SYSTEM)

# draw2d: 2D drawing on the screens, Biscotti::Screen's layers and Biscotti::Canvas, with cairo on the CPU.
# Cairo is built with fontconfig, so fontconfig and libxml2 come along, though nothing calls them.
set(BISCOTTI_CORE_DRAW2D_SOURCES
    "${BISCOTTI_CORE_DIR}/present/Biscotti2D.cpp"
    "${BISCOTTI_CORE_DIR}/present/BiscottiScreen.cpp")
set(BISCOTTI_CORE_DRAW2D_HEADERS
    "${BISCOTTI_CORE_DIR}/present/Biscotti2D.h"
    "${BISCOTTI_CORE_DIR}/present/BiscottiScreen.h"
    "${BISCOTTI_CORE_DIR}/present/Draw2DRegion.h")
set(BISCOTTI_CORE_DRAW2D_NEEDS screen)
set(BISCOTTI_CORE_DRAW2D_DEPS cairo pixman-1 fontconfig freetype png16 xml2)
set(BISCOTTI_CORE_DRAW2D_SYSTEM "${DEVKITPRO}/portlibs/ppc/lib/libz.a")

# AssetPack inflates with the PPC portlibs' zlib, TitleFiles needs libmocha's headers and Biscotti2D
# cairo's and FreeType's; only those files see them. Source properties belong to the directory that
# builds them, so this runs from it.
function(_biscotti_core_source_properties)
    set_source_files_properties("${BISCOTTI_CORE_DIR}/present/AssetPack.cpp" PROPERTIES INCLUDE_DIRECTORIES "${DEVKITPRO}/portlibs/ppc/include")
    set_source_files_properties("${BISCOTTI_CORE_DIR}/present/TitleFiles.cpp" PROPERTIES INCLUDE_DIRECTORIES "${DEVKITPRO}/wut/usr/include")
    set_source_files_properties("${BISCOTTI_CORE_DIR}/present/Biscotti2D.cpp" PROPERTIES INCLUDE_DIRECTORIES "${DEPS_PREFIX}/include/cairo;${DEPS_PREFIX}/include/freetype2")
endfunction()

function(_biscotti_core_library component)
    string(TOUPPER "${component}" upper)
    set(name biscotticore_${component})
    if(TARGET ${name} OR NOT BISCOTTI_CORE_${upper}_SOURCES)
        return()
    endif()
    add_library(${name} STATIC ${BISCOTTI_CORE_${upper}_SOURCES})
    set_target_properties(${name} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    target_compile_options(${name} PRIVATE -O2 -Wall)
    target_include_directories(${name} PRIVATE ${BISCOTTI_CORE_INCLUDES})
    if(DEFINED DEPS_PREFIX)
        target_include_directories(${name} PRIVATE "${DEPS_PREFIX}/include")
    endif()
    target_include_directories(${name} PRIVATE "${BISCOTTI_CORE_DIR}/deps/compat")
endfunction()

function(add_biscotti_core target)
    cmake_parse_arguments(PARSE_ARGV 1 core "" "" "COMPONENTS;DEPS")
    # The components named and every one they need, in the order the lists above give.
    set(wanted ${core_COMPONENTS})
    set(added "")
    while(wanted)
        list(POP_FRONT wanted component)
        if(NOT component IN_LIST BISCOTTI_CORE_COMPONENTS)
            message(FATAL_ERROR "add_biscotti_core: ${component} isn't a component (${BISCOTTI_CORE_COMPONENTS})")
        endif()
        if(NOT component IN_LIST added)
            list(APPEND added ${component})
            string(TOUPPER "${component}" upper)
            list(APPEND wanted ${BISCOTTI_CORE_${upper}_NEEDS})
        endif()
    endwhile()

    _biscotti_core_source_properties()
    set(libraries "")
    set(deps ${core_DEPS})
    set(system "")
    foreach(component IN LISTS BISCOTTI_CORE_COMPONENTS)
        if(component IN_LIST added)
            string(TOUPPER "${component}" upper)
            _biscotti_core_library(${component})
            if(TARGET biscotticore_${component})
                list(APPEND libraries biscotticore_${component})
            endif()
            list(APPEND deps ${BISCOTTI_CORE_${upper}_DEPS})
            list(APPEND system ${BISCOTTI_CORE_${upper}_SYSTEM})
        endif()
    endforeach()
    # libwiiucompat goes last, since curl, OpenSSL and FFmpeg call into it too.
    if("wiiucompat" IN_LIST deps)
        list(REMOVE_ITEM deps wiiucompat)
        list(APPEND deps wiiucompat)
    endif()
    list(REMOVE_DUPLICATES deps)
    list(REMOVE_DUPLICATES system)
    set(archives "")
    foreach(dep IN LISTS deps)
        set(archive "${DEPS_PREFIX}/lib/lib${dep}.a")
        if(NOT DEFINED DEPS_PREFIX OR NOT EXISTS "${archive}")
            message(FATAL_ERROR "add_biscotti_core: ${archive} isn't there, set DEPS_PREFIX or build the deps")
        endif()
        list(APPEND archives "${archive}")
    endforeach()
    set(libm "")
    if("m" IN_LIST system)
        list(REMOVE_ITEM system m)
        set(libm m)
    endif()

    target_include_directories(${target} PRIVATE ${BISCOTTI_CORE_INCLUDES})
    if(DEFINED DEPS_PREFIX)
        target_include_directories(${target} PRIVATE "${DEPS_PREFIX}/include")
    endif()
    target_link_libraries(${target} PRIVATE -Wl,--start-group ${libraries} ${archives} ${system} -Wl,--end-group ${libm})
    # OpenSSL seeds its DRBG from libwiiucompat's getentropy but refers to it only weakly, which pulls
    # nothing out of an archive, and libwiiucompat's pthread key hooks come in with it. __wut_nanosleep
    # is required for the same reason: an app that never calls into posixcalls.o would keep wut's.
    if("wiiucompat" IN_LIST deps)
        target_link_options(${target} PRIVATE -Wl,--require-defined=getentropy -Wl,--require-defined=__wut_nanosleep)
    endif()
    set_property(TARGET ${target} PROPERTY BISCOTTI_CORE_COMPONENTS ${added})
endfunction()

# The type checks ffmpeg_set runs, for a native app that doesn't call it: check-codearea.py with the
# ceiling of CODEAREA_TYPE (and CODEAREA_BUDGET_MIB if set), and check-no-webkit.py, which fails the
# link when WebKit or JSC is in it. Call it after the app's own check-codearea step.
function(biscotti_native_checks target)
    if(NOT CODEAREA_TYPE STREQUAL "native")
        message(FATAL_ERROR "biscotti_native_checks: ${target} needs set(CODEAREA_TYPE native) first")
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(budget_args "")
    if(DEFINED CODEAREA_BUDGET_MIB)
        set(budget_args --budget "${CODEAREA_BUDGET_MIB}")
    endif()
    if(NOT ESPRESSO_BRANCH_RELOCS)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${Python3_EXECUTABLE}" "${BISCOTTI_CORE_DIR}/check-codearea.py" "$<TARGET_FILE:${target}>"
                    ${budget_args} --type native
            VERBATIM)
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${Python3_EXECUTABLE}" "${BISCOTTI_CORE_DIR}/check-no-webkit.py" "$<TARGET_FILE:${target}>"
        VERBATIM)
endfunction()
