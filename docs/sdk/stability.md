# Stability

Written by `check-stability.py --write` from the marks in the headers, and checked in CI, so
edit the headers, not this page.

This is Biscotti 0.2.0: `BISCOTTI_VERSION_MAJOR`, `_MINOR` and `_PATCH` in
`BiscottiVersion.h`, which `Biscotti.h` brings in, with `Biscotti::version()` and
`Biscotti::versionString()` for the engine the app linked. `window.wiiu` is at 1.27.0,
numbered on its own in `BridgeVersion.h`, since pages check that one. The engine logs both at
the start of `initialize()` as
`biscotti: 0.2.0, window.wiiu 1.27.0`.

## What the marks mean

- **Public**: for apps. It stays as it is through a minor release. At 0.x a change to it comes
  with the next minor and a line in that release's notes; from 1.0 it takes a major.
- **Provisional**: for apps, but its shape can still change in any release.
- **Internal**: the engine's own, or its test apps'. Not for apps, and it changes when the engine
  needs it to.

Native headers make no binary promise at 0.x: apps build the engine from source.

A member of a class goes with its class unless the table lists it. In the headers each mark is
a comment line of its own right above the declaration's comment. The native tier's headers
(`BiscottiScreen.h`, `Biscotti2D.h`, `BiscottiInput.h`, `BiscottiAudio.h`, `BiscottiMedia.h`,
`BiscottiNet.h`) carry one mark in their top comment, and each declaration in one takes it
unless a line of its own says otherwise.

A declaration with `BISCOTTI_DEPRECATED("use X")` in front of it is on its way out, and the table
says so. [Versions](versioning.md) has how long it stays.

## Moved in 0.1

The engine's measurements and test hooks moved out of `Biscotti.h` into `BiscottiInternal.h`:
`PlayerHealth` and `playerHealth`, `takePaintThreadsLine`, `compositingMemory`, `reopenCookieJar`,
`checkThreadSuspend`, `collectOnCollectorThread` and `threadStops`. `Biscotti.h` still includes
`BiscottiInternal.h` for 0.1, so code that reached them through it builds as before. Defining
`BISCOTTI_PUBLIC_ONLY` leaves it out, which 0.2 does for everyone. No header moved or changed name.

## Changed in 0.2

- `Biscotti.h` leaves `BiscottiInternal.h` out unless `BISCOTTI_WITH_INTERNAL` is defined. Code
  that uses a name from it includes `BiscottiInternal.h` itself. `BISCOTTI_PUBLIC_ONLY` does
  nothing now.
- `Biscotti::Player` moved, unchanged, to `BiscottiPlayer.h`, which `Biscotti.h` includes.
- The native tier's headers are new, and provisional.

## Deprecated

Nothing is deprecated in this release.

## Declarations

| Header | Declaration | Mark |
|---|---|---|
| `Biscotti.h` | `initialize` | Public |
| `Biscotti.h` | `linkUp` | Provisional |
| `Biscotti.h` | `GPU` | Provisional |
| `Biscotti.h` | `startCompositing` | Provisional |
| `Biscotti.h` | `stopCompositing` | Provisional |
| `Biscotti.h` | `mapHost` | Public |
| `Biscotti.h` | `addTrustRoots` | Public |
| `Biscotti.h` | `trustRootsFile` | Public |
| `Biscotti.h` | `defaultUserAgent` | Public |
| `Biscotti.h` | `setAdFilterList` | Provisional |
| `Biscotti.h` | `setAdFilterListInBackground` | Provisional |
| `Biscotti.h` | `setDiskCacheSize` | Public |
| `Biscotti.h` | `cookiesKeptOnDisk` | Provisional |
| `Biscotti.h` | `saveStorage` | Provisional |
| `Biscotti.h` | `iterate` | Public |
| `Biscotti.h` | `setMemoryExhaustedHandler` | Provisional |
| `Biscotti.h` | `releaseCachedPages` | Provisional |
| `Biscotti.h` | `shutdown` | Public |
| `Biscotti.h` | `stopCommunity` | Provisional |
| `Biscotti.h` | `setFormControlSkin` | Provisional |
| `Biscotti.h` | `trustLocalFolder` | Provisional |
| `Biscotti.h` | `setUserStyleSheet` | Public |
| `Biscotti.h` | `setElementPlayers` | Provisional |
| `Biscotti.h` | `setMediaNeedsGesture` | Provisional |
| `Biscotti.h` | `setMediaInputWindow` | Provisional |
| `Biscotti.h` | `Key` | Public |
| `Biscotti.h` | `Pointer` | Public |
| `Biscotti.h` | `ScrollPhase` | Public |
| `Biscotti.h` | `ScrollAt` | Public |
| `Biscotti.h` | `TextField` | Public |
| `Biscotti.h` | `ViewClient` | Public |
| `Biscotti.h` | `ViewClient::textFieldTapped` | Provisional |
| `Biscotti.h` | `ViewClient::exitRequested` | Provisional |
| `Biscotti.h` | `ViewClient::trailer` | Provisional |
| `Biscotti.h` | `ViewClient::chatStart` | Provisional |
| `Biscotti.h` | `Sounds` | Provisional |
| `Biscotti.h` | `RemoteInfo` | Provisional |
| `Biscotti.h` | `Remotes` | Provisional |
| `Biscotti.h` | `Idle` | Provisional |
| `Biscotti.h` | `View` | Public |
| `Biscotti.h` | `View::stoppedScript` | Provisional |
| `Biscotti.h` | `View::wantsFrame` | Provisional |
| `Biscotti.h` | `View::setCompositing` | Provisional |
| `Biscotti.h` | `View::composite` | Provisional |
| `Biscotti.h` | `View::compositedTexture` | Provisional |
| `Biscotti.h` | `View::textureShown` | Provisional |
| `Biscotti.h` | `View::CompositeCosts` | Internal |
| `Biscotti.h` | `View::lastCompositeCosts` | Internal |
| `Biscotti.h` | `View::wantsRawPointer` | Provisional |
| `Biscotti.h` | `View::okSendsEnter` | Provisional |
| `Biscotti.h` | `View::enterForOk` | Provisional |
| `Biscotti.h` | `View::setDiscovery` | Provisional |
| `Biscotti.h` | `View::setWake` | Provisional |
| `Biscotti.h` | `View::setCommunity` | Provisional |
| `Biscotti.h` | `View::setConnect` | Provisional |
| `Biscotti.h` | `View::setVideoMode` | Provisional |
| `Biscotti.h` | `View::setSounds` | Provisional |
| `Biscotti.h` | `View::setRemotes` | Provisional |
| `Biscotti.h` | `View::setIdle` | Provisional |
| `Biscotti.h` | `View::idleChanged` | Provisional |
| `Biscotti.h` | `View::pressableAt` | Provisional |
| `Biscotti.h` | `View::Input` | Provisional |
| `Biscotti.h` | `View::setInput` | Provisional |
| `Biscotti.h` | `View::GamePad` | Provisional |
| `Biscotti.h` | `View::setGamePad` | Provisional |
| `Biscotti.h` | `View::gamePadButton` | Provisional |
| `Biscotti.h` | `View::gamePadSticks` | Provisional |
| `Biscotti.h` | `View::slowLoadReport` | Provisional |
| `BiscottiPlayer.h` | `Player` | Public |
| `BiscottiBrowsing.h` | `Rect` | Public |
| `BiscottiBrowsing.h` | `Security` | Public |
| `BiscottiBrowsing.h` | `Certificate` | Public |
| `BiscottiBrowsing.h` | `PopupItem` | Public |
| `BiscottiBrowsing.h` | `Popup` | Public |
| `BiscottiBrowsing.h` | `HitTest` | Public |
| `BiscottiBrowsing.h` | `kMediaElementsVersion` | Provisional |
| `BiscottiBrowsing.h` | `MediaQuality` | Provisional |
| `BiscottiBrowsing.h` | `MediaTrack` | Provisional |
| `BiscottiBrowsing.h` | `MediaCue` | Provisional |
| `BiscottiBrowsing.h` | `MediaElement` | Provisional |
| `BiscottiBrowsing.h` | `MediaCommand` | Provisional |
| `BiscottiBrowsing.h` | `MediaInput` | Provisional |
| `BiscottiBrowsing.h` | `FullscreenElement` | Provisional |
| `BiscottiBrowsing.h` | `TabClient` | Public |
| `BiscottiBrowsing.h` | `TabClient::newWindowFor` | Provisional |
| `BiscottiBrowsing.h` | `TabClient::leaveSite` | Provisional |
| `BiscottiBrowsing.h` | `TabClient::fileChooserRefusedFor` | Provisional |
| `BiscottiBrowsing.h` | `TabClient::downloadRefusedFor` | Provisional |
| `BiscottiBrowsing.h` | `TabClient::fullscreenChanged` | Provisional |
| `BiscottiBrowsing.h` | `Tab` | Public |
| `BiscottiBrowsing.h` | `Tab::mayClose` | Provisional |
| `BiscottiBrowsing.h` | `Tab::Pointed` | Provisional |
| `BiscottiBrowsing.h` | `Tab::mediaElements` | Provisional |
| `BiscottiBrowsing.h` | `Tab::mediaCommand` | Provisional |
| `BiscottiBrowsing.h` | `Tab::videoPlayerEnded` | Provisional |
| `BiscottiBrowsing.h` | `Tab::fullscreenElement` | Provisional |
| `BiscottiBrowsing.h` | `Tab::exitFullscreen` | Provisional |
| `BiscottiBrowsing.h` | `deleteCookies` | Public |
| `BiscottiBrowsing.h` | `deleteStoredData` | Public |
| `BiscottiBrowsing.h` | `deleteSiteData` | Public |
| `BiscottiBrowsing.h` | `HostDataDeleted` | Provisional |
| `BiscottiBrowsing.h` | `deleteHostData` | Provisional |
| `BiscottiBrowsing.h` | `signInAllowed` | Provisional |
| `BiscottiBrowsing.h` | `setProxy` | Public |
| `BiscottiBrowsing.h` | `setLanguages` | Public |
| `BiscottiBrowsing.h` | `setScriptTimeLimit` | Public |
| `BiscottiVersion.h` | `BISCOTTI_VERSION_MAJOR` | Public |
| `BiscottiVersion.h` | `BISCOTTI_VERSION_MINOR` | Public |
| `BiscottiVersion.h` | `BISCOTTI_VERSION_PATCH` | Public |
| `BiscottiVersion.h` | `BISCOTTI_VERSION` | Public |
| `BiscottiVersion.h` | `BISCOTTI_VERSION_STRING` | Public |
| `BiscottiVersion.h` | `BISCOTTI_DEPRECATED` | Public |
| `BiscottiVersion.h` | `version` | Public |
| `BiscottiVersion.h` | `versionString` | Public |
| `BiscottiInternal.h` | `takePaintThreadsLine` | Internal |
| `BiscottiInternal.h` | `CompositingMemory` | Internal |
| `BiscottiInternal.h` | `compositingMemory` | Internal |
| `BiscottiInternal.h` | `reopenCookieJar` | Internal |
| `BiscottiInternal.h` | `checkThreadSuspend` | Internal |
| `BiscottiInternal.h` | `collectOnCollectorThread` | Internal |
| `BiscottiInternal.h` | `ThreadStops` | Internal |
| `BiscottiInternal.h` | `threadStops` | Internal |
| `BiscottiPlayerHealth.h` | `PlayerHealth` | Internal |
| `BiscottiPlayerHealth.h` | `playerHealth` | Internal |
| `present/BiscottiScreen.h` | `Display` | Provisional |
| `present/BiscottiScreen.h` | `Layer` | Provisional |
| `present/BiscottiScreen.h` | `Screen` | Provisional |
| `present/Biscotti2D.h` | `Color` | Provisional |
| `present/Biscotti2D.h` | `Image` | Provisional |
| `present/Biscotti2D.h` | `Font` | Provisional |
| `present/Biscotti2D.h` | `TextSize` | Provisional |
| `present/Biscotti2D.h` | `Canvas` | Provisional |
| `present/Biscotti2D.h` | `wellFormedUtf8` | Provisional |
| `present/BiscottiInput.h` | `Controller` | Provisional |
| `present/BiscottiInput.h` | `controllerName` | Provisional |
| `present/BiscottiInput.h` | `kRemoteSlots` | Provisional |
| `present/BiscottiInput.h` | `kGamePadSlot` | Provisional |
| `present/BiscottiInput.h` | `kInputSlots` | Provisional |
| `present/BiscottiInput.h` | `buttonName` | Provisional |
| `present/BiscottiInput.h` | `Stick` | Provisional |
| `present/BiscottiInput.h` | `TouchPoint` | Provisional |
| `present/BiscottiInput.h` | `PointerPoint` | Provisional |
| `present/BiscottiInput.h` | `ControllerState` | Provisional |
| `present/BiscottiInput.h` | `InputEvent` | Provisional |
| `present/BiscottiInput.h` | `Rumble` | Provisional |
| `present/BiscottiInput.h` | `Input` | Provisional |
| `present/BiscottiAudio.h` | `AudioRoute` | Provisional |
| `present/BiscottiAudio.h` | `audioRouteName` | Provisional |
| `present/BiscottiAudio.h` | `nextAudioRoute` | Provisional |
| `present/BiscottiAudio.h` | `AudioStream` | Provisional |
| `present/BiscottiAudio.h` | `Sound` | Provisional |
| `present/BiscottiAudio.h` | `Audio` | Provisional |
| `media/BiscottiMedia.h` | `Kind` | Provisional |
| `media/BiscottiMedia.h` | `Codec` | Provisional |
| `media/BiscottiMedia.h` | `codecName` | Provisional |
| `media/BiscottiMedia.h` | `Track` | Provisional |
| `media/BiscottiMedia.h` | `Sample` | Provisional |
| `media/BiscottiMedia.h` | `OpenOptions` | Provisional |
| `media/BiscottiMedia.h` | `File` | Provisional |
| `media/BiscottiMedia.h` | `Pcm` | Provisional |
| `media/BiscottiMedia.h` | `AudioDecoder` | Provisional |
| `media/BiscottiMedia.h` | `VideoDecoder` | Provisional |
| `media/BiscottiNet.h` | `Link` | Provisional |
| `media/BiscottiNet.h` | `link` | Provisional |
| `media/BiscottiNet.h` | `formatAddress` | Provisional |
| `media/BiscottiNet.h` | `waitUp` | Provisional |
| `media/BiscottiNet.h` | `setLinkSource` | Provisional |
| `media/BiscottiNet.h` | `setLog` | Provisional |
| `media/BiscottiNet.h` | `tuning` | Provisional |
| `media/BiscottiNet.h` | `setTuning` | Provisional |
| `media/BiscottiNet.h` | `tuneSocket` | Provisional |
| `media/BiscottiNet.h` | `closeSocket` | Provisional |
| `media/BiscottiNet.h` | `openSockets` | Provisional |
| `media/BiscottiNet.h` | `noCancel` | Provisional |
| `media/BiscottiNet.h` | `GetOptions` | Provisional |
| `media/BiscottiNet.h` | `GetResult` | Provisional |
| `media/BiscottiNet.h` | `get` | Provisional |
| `media/BiscottiNet.h` | `Found` | Provisional |
| `media/BiscottiNet.h` | `DiscoverResult` | Provisional |
| `media/BiscottiNet.h` | `discover` | Provisional |

## Headers apps include

Every engine header an app in this repo includes, with the mark in its top comment. A header
that isn't listed here or above is internal.

| Header | Mark | Included by |
|---|---|---|
| `present/AppRemotes.h` | Provisional | biscottiweb, litefinu, redditu, spotifyconnectu, twitchu |
| `present/AppSounds.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `media/AudioOutput.h` | Internal | spotifyconnectu |
| `port/Source/WebKitLegacy/wiiu/Biscotti.h` | each declaration | the embedding headers |
| `present/Biscotti2D.h` | each declaration | the embedding headers |
| `present/BiscottiApp.h` | Provisional | audiodemo, biscottiplayer, biscottiweb, coresample, draw2d, inputdemo, litefinu, mediatest, nativeapp template, netdemo, redditu, spotifyconnectu, twitchu |
| `present/BiscottiAudio.h` | each declaration | audiodemo, biscottiplayer |
| `port/Source/WebKitLegacy/wiiu/BiscottiBrowsing.h` | each declaration | biscottiweb, litefinu, redditu, spotifyconnectu, twitchu |
| `present/BiscottiInput.h` | each declaration | audiodemo, biscottiplayer, inputdemo, nativeapp template |
| `port/Source/WebKitLegacy/wiiu/BiscottiInternal.h` | each declaration | the embedding headers |
| `port/Source/WebKitLegacy/wiiu/BiscottiLog.h` | Provisional | biscottiweb, litefinu, redditu, twitchu |
| `media/BiscottiMedia.h` | each declaration | biscottiplayer, mediatest |
| `media/BiscottiNet.h` | each declaration | biscottiplayer, netdemo |
| `port/Source/WebKitLegacy/wiiu/BiscottiPlayer.h` | each declaration | the embedding headers |
| `port/Source/WebKitLegacy/wiiu/BiscottiPlayerHealth.h` | each declaration | the embedding headers |
| `present/BiscottiProfile.h` | Provisional | biscottiweb, spotifyconnectu |
| `present/BiscottiScreen.h` | each declaration | audiodemo, biscottiplayer, draw2d, inputdemo, nativeapp template |
| `port/Source/WebKitLegacy/wiiu/BiscottiVersion.h` | each declaration | the embedding headers |
| `present/BootImage.h` | Internal | litefinu, redditu, spotifyconnectu, twitchu |
| `present/BoundedWait.h` | Provisional | biscottiweb, litefinu, redditu, twitchu |
| `present/Captions.h` | Internal | biscottiweb |
| `present/CardFile.h` | Internal | biscottiweb, litefinu, redditu, spotifyconnectu, twitchu |
| `port/Source/WebKitLegacy/wiiu/ConnectModel.h` | Provisional | spotifyconnectu |
| `media/ConsoleProxy.h` | Provisional | biscottiweb |
| `media/CurlFetcher.h` | Internal | biscottiplayer, biscottiweb, litefinu, twitchu |
| `port/Source/WebKitLegacy/wiiu/Discovery.h` | Provisional | the embedding headers |
| `present/Draw2DRegion.h` | Provisional | the embedding headers |
| `media/ElementPlayers.h` | Provisional | biscottiweb, litefinu, redditu |
| `present/EngineSupport.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `present/ErrorPage.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `media/Fetcher.h` | Internal | twitchu |
| `present/Foreground.h` | Provisional | spotifyconnectu |
| `present/GamePadControls.h` | Provisional | litefinu, redditu |
| `present/GamePadGestures.h` | Internal | biscottiweb |
| `present/GamePadInput.h` | Provisional | biscottiweb, litefinu, redditu, spotifyconnectu, twitchu |
| `present/GamePadPage.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `present/Heartbeat.h` | Internal | biscottiweb, litefinu, redditu, spotifyconnectu, twitchu |
| `media/Hls.h` | Internal | biscottiweb |
| `present/HomebrewCommunity.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `present/Idle.h` | Provisional | biscottiweb, spotifyconnectu |
| `present/IdleFrames.h` | Internal | biscottiweb |
| `present/IdlePage.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `present/IdleScreen.h` | Provisional | biscottiweb, litefinu, redditu, spotifyconnectu, twitchu |
| `present/LayerPattern.h` | Internal | biscottiweb |
| `port/Source/WebKitLegacy/wiiu/LoadWatch.h` | Internal | biscottiweb |
| `present/LoopPacing.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `present/MediaControls.h` | Internal | biscottiweb |
| `present/MediaToolbar.h` | Internal | biscottiweb |
| `present/NativeAssets.h` | Provisional | biscottiweb |
| `present/OutOfMemory.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `media/audio/Output.h` | Internal | biscottiweb, litefinu, redditu, spotifyconnectu, twitchu |
| `present/PageGestures.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `present/PageKeyboard.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `media/PagePlayer.h` | Provisional | twitchu |
| `present/PageSounds.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `present/profiler.h` | Provisional | biscottiweb |
| `port/Source/WebKitLegacy/wiiu/ReleasePolicy.h` | Internal | biscottiweb |
| `port/Source/WebKitLegacy/wiiu/ReplacementFiles.h` | Internal | spotifyconnectu, twitchu |
| `present/Screen.h` | Provisional | biscottiplayer, biscottiweb, coresample, draw2d, litefinu, mediatest, netdemo, redditu, spotifyconnectu, twitchu |
| `deps/compat/../../../webkit/port/Source/WebCore/platform/wiiu/SocketSetupWiiU.h` | Internal | spotifyconnectu |
| `present/SoundTail.h` | Internal | biscottiweb |
| `present/SoundTrace.h` | Internal | biscottiweb |
| `present/StartNotice.h` | Internal | biscottiweb, litefinu, redditu, spotifyconnectu, twitchu |
| `port/Source/WebKitLegacy/wiiu/StoragePaths.h` | Provisional | audiodemo, biscottiplayer, coresample, draw2d, inputdemo, litefinu, mediatest, nativeapp template, netdemo |
| `port/Source/WebKitLegacy/wiiu/StorageSave.h` | Provisional | spotifyconnectu |
| `present/TextMeasure.h` | Internal | biscottiweb, twitchu |
| `media/Thread.h` | Internal | litefinu, twitchu |
| `present/TitleFiles.h` | Internal | biscottiweb, litefinu, redditu, spotifyconnectu, twitchu |
| `present/UiPage.h` | Provisional | litefinu, redditu, spotifyconnectu, twitchu |
| `present/UiSoundBank.h` | Internal | biscottiweb |
| `present/UiSoundTriggers.h` | Internal | biscottiweb |
| `port/Source/WebKitLegacy/wiiu/VideoMode.h` | Provisional | biscottiweb |
| `media/audio/Voices.h` | Internal | litefinu, twitchu |
| `media/audio/Wav.h` | Internal | litefinu, twitchu |
| `deps/compat/wiiucompat.h` | Provisional | biscottiweb, redditu, spotifyconnectu, twitchu |
