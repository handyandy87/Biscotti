# WebKitLegacy for the Wii U: the embedding in wiiu/, from the C++ half of webkitty's MorphOS one.
# It paints into a Cairo image surface the app puts on screen and takes key and pointer events from
# the app; there's no windowing system under it.
list(APPEND WebKitLegacy_PRIVATE_INCLUDE_DIRECTORIES
    "${WEBKITLEGACY_DIR}/wiiu"
    "${WEBKITLEGACY_DIR}/wiiu/WebCoreSupport"
    "${WEBCORE_DIR}/platform/graphics/wiiu"
    "${WEBCORE_DIR}/platform/wiiu"
)

list(APPEND WebKitLegacy_PRIVATE_LIBRARIES
    Cairo::Cairo
    Fontconfig::Fontconfig
)

# For size and alignment, like WebCore.
list(APPEND WebKitLegacy_COMPILE_OPTIONS -Os -mstrict-align)

# AX's owner from the player's audio layer, which the engine starts AX through at startup and
# quits it through at exit, and the pieces Web Audio plays and decodes through: the voices, an
# AudioOutput, whole files through FfmpegDemuxer and AudioDecoder, and the fragmented MP4 a page
# appends through MSE, parsed by AppendParser. Every app that links the engine gets them from here,
# and links avformat, avcodec and swresample for them. An app that compiles the same files itself
# keeps its own copies.
list(APPEND WebKitLegacy_PRIVATE_INCLUDE_DIRECTORIES
    "${CMAKE_SOURCE_DIR}/../../media"
)
list(APPEND WebKitLegacy_SOURCES
    "${CMAKE_SOURCE_DIR}/../../media/AppendParser.cpp"
    "${CMAKE_SOURCE_DIR}/../../media/AudioDecoder.cpp"
    "${CMAKE_SOURCE_DIR}/../../media/AudioFile.cpp"
    "${CMAKE_SOURCE_DIR}/../../media/AudioOutput.cpp"
    "${CMAKE_SOURCE_DIR}/../../media/FfmpegDemuxer.cpp"
    "${CMAKE_SOURCE_DIR}/../../media/Fmp4Demuxer.cpp"
    "${CMAKE_SOURCE_DIR}/../../media/audio/Layout.cpp" "${CMAKE_SOURCE_DIR}/../../media/audio/Loudness.cpp"
    "${CMAKE_SOURCE_DIR}/../../media/audio/Output.cpp"
    "${CMAKE_SOURCE_DIR}/../../media/audio/HoldTrace.cpp"
    "${CMAKE_SOURCE_DIR}/../../media/audio/Voices.cpp"
)

list(APPEND WebKitLegacy_SOURCES
    wiiu/BackForwardList.cpp
    wiiu/Bridge.cpp
    wiiu/CacheModel.cpp
    wiiu/CommunityBinding.cpp
    wiiu/Community.cpp
    wiiu/CommunityFormat.cpp
    wiiu/CommunityJpeg.cpp
    wiiu/CommunityOlv.cpp
    wiiu/CompositorChecks.cpp
    wiiu/ConnectBinding.cpp
    wiiu/Discovery.cpp
    wiiu/DiscoveryBinding.cpp
    wiiu/Wake.cpp
    wiiu/GamePadBinding.cpp
    wiiu/MemoryBreakdown.cpp
    wiiu/NetworkSession.cpp
    wiiu/PlayerBinding.cpp
    wiiu/PopupMenu.cpp
    wiiu/WebApplicationCache.cpp
    wiiu/WebDocumentLoader.cpp
    wiiu/WebFrame.cpp
    wiiu/Biscotti.cpp
    wiiu/BiscottiBrowsing.cpp
    wiiu/WebPage.cpp
    wiiu/WebProcess.cpp

    wiiu/WebCoreSupport/LegacyHistoryItemClient.cpp
    wiiu/WebCoreSupport/WebChromeClient.cpp
    wiiu/WebCoreSupport/WebContextMenuClient.cpp
    wiiu/WebCoreSupport/WebCryptoClient.cpp
    wiiu/WebCoreSupport/WebEditorClient.cpp
    wiiu/WebCoreSupport/WebFrameLoaderClient.cpp
    wiiu/WebCoreSupport/WebFrameNetworkingContext.cpp
    wiiu/WebCoreSupport/WebPageGroup.cpp
    wiiu/WebCoreSupport/WebPlatformStrategies.cpp
    wiiu/WebCoreSupport/WebPluginInfoProvider.cpp
    wiiu/WebCoreSupport/WebProgressTrackerClient.cpp
    wiiu/WebCoreSupport/WebVisitedLinkStore.cpp

    wiiu/storage/WebDatabaseProvider.cpp
    wiiu/storage/WebStorageTrackerClient.cpp
)

# The ad filter: Brave's Adblock Plus parser, under the MPL-2.0 its files carry, from webkitty's
# MorphOS embedding as it is.
list(APPEND WebKitLegacy_PRIVATE_INCLUDE_DIRECTORIES
    "${WEBKITLEGACY_DIR}/morphos/ABPFilterParser"
)
list(APPEND WebKitLegacy_SOURCES
    morphos/ABPFilterParser/ABPFilterParser.cpp
    morphos/ABPFilterParser/BloomFilter.cpp
    morphos/ABPFilterParser/cosmeticFilter.cpp
    morphos/ABPFilterParser/filter.cpp
    morphos/ABPFilterParser/hashFn.cpp
)

list(APPEND WebKitLegacy_PUBLIC_FRAMEWORK_HEADERS
    wiiu/CompositorChecks.h
    wiiu/WebKit.h
    wiiu/Biscotti.h
    wiiu/BiscottiBrowsing.h
    wiiu/WebPage.h
    wiiu/WebProcess.h
    wiiu/WebViewDelegate.h
)
