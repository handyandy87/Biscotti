# engine

The web engine Biscotti Web, TwitchU, LitefinU, Connect and RedditU build on, ported from webkitty, the MorphOS WebKit
behind Wayfarer. webkitty already builds for 32-bit big-endian PowerPC with GCC as one process
with static libraries, and MorphOS has no paged memory and no signals, so most of what Cafe OS
needs is there. It's WTF, JavaScriptCore with the asm LLInt and the baseline and DFG JITs, on a JavaScriptCore this
new, WebCore painting with Cairo on the CPU, and WebKitLegacy with a Wii U embedding in
`port/Source/WebKitLegacy/wiiu`. Apps build on its namespace, `Biscotti`, in `Biscotti.h` and
`BiscottiBrowsing.h`.

The player decodes H.264 with moonlight-wiiu's decoder and audio with FFmpeg. Each app links one of
the FFmpeg sets in `deps/ffmpeg-sets.txt`, so it carries only the codecs it needs, and
`check-notice-sets.py` fails when an app's NOTICE describes a different set than the one it links.

Nothing from webkitty, ICU or the libraries WebCore needs is committed. `fetch.sh` gets them at
pinned versions and checksums into `src/` and lays the port over webkitty: the files in `port/`
are copied in, and `webkitty.patch` holds the edits to webkitty's own files.
