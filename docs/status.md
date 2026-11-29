# Status

## Where it stands

WTF and JavaScriptCore build for the console and run there. Every checksum matches the Mac's, so
CLoop computes the same answers big-endian, and all of Starshot's boot scripts parse and register.

| test | Mac CLoop | Wii U |
|---|---|---|
| objects | 17.6 ms | 231 ms |
| closures | 15.0 ms | 125 ms |
| strings | 24.5 ms | 413 ms |
| json | 4.8 ms | 35 ms |
| arrays | 12.5 ms | 144 ms |
| vdom | 10.8 ms | 318 ms |
| regexp | 11.9 ms | 140 ms |
| classes | 26.4 ms | 308 ms |
| math | 11.0 ms | 178 ms |
| suite total | 134 ms | 1,893 ms |
| Starshot's boot chunks, parse and register | 32 ms | 446 ms |
| one Homepage GQL answer, JSON.parse | 2.6 ms | 6.4 ms |

That's about 14x the same CLoop build on an M2 Max, and 24-29x macOS's own JavaScriptCore with its
JIT off. vdom, the test that allocates the most, is the outlier at 29x the Mac's CLoop.

On an M2 Max, with every checksum the same across the three:

| engine | suite | Starshot's boot chunks, parse and register |
|---|---|---|
| CLoop, this tree | 134 ms | 32 ms |
| macOS JavaScriptCore, interpreter only | 65 ms | 19 ms |
| macOS JavaScriptCore, JIT | 19 ms | 19 ms |

WebCore and WebKitLegacy build, and webtest shows its test page on the TV at about 29 frames a
second, with every GamePad button reaching it. The engine starts in 1.7 s, the test page loads in
0.6 s, and its first frame with content takes 0.2 s, later ones 29 to 46 ms.
That first frame took 2.7 s while FreeType read the font off the SD card, a glyph at a time.
Those frame times went through OSScreen. Through the GX2 screen, screentest's checks all pass on
the console in both layouts, and Starshot's page frames in webtest take 73.5 ms on average, against
134 ms through OSScreen. playertest decodes 720p there at 8.2 ms a frame and plays 30 s of audio and
video with no underruns, but webtest's player hit a decoder error on its first console run, and
what fixes that hasn't been back on the console. texmaptest's checks all pass in Cemu, and composited pages draw on the
console.

Known gaps:

- wut has no pthread key hooks, so libwiiucompat brings them (`deps/compat/threadkeys.c`).
  Anything that links libsysbase's pthread keys without libwiiucompat gets ENOSYS.
- devkitPPC's prebuilt libstdc++ and libsupc++ still have stwcx. without a dcbst in their locale,
  filesystem and exception code, which `check-stwcx.py` lets through. Nothing in the engine runs
  those on two cores at once that I know of.
- `CompactVariant` packs small values into the wrong end of its 64-bit word on big-endian.
  webkitty already uses `Variant` in its place in all of WebCore's uses on MorphOS, and those
  guards cover the Wii U too.
- Typed arrays keep their elements in the console's own byte order, the way a DataView with
  `littleEndian` false reads them. Copies between typed arrays of different types already go through
  the element accessor. What's off on big-endian is the raw-memory fast path from a JSArray to a typed array
  (`set`, `TypedArray.from` and `of`), which goes an element at a time.
- `WEBKIT_TYPED_ARRAY_LE=1` keeps multi-byte typed array elements little-endian instead, the order
  every other browser has and pages that pun views over one buffer expect. It's off by default.
  With it on, every C++ element read and write and Atomics swap, the LLInt loads 16 and 32-bit
  integer elements byte-reversed and sends float elements to the C++ slow path, the baseline JIT's
  inline caches and the DFG load and store Int16, Uint16, Int32, Uint32, Float32 and Float64
  elements byte-reversed (`lhbrx`/`lwbrx`/`sthbrx`/`stwbrx`, floats through the stack), and WebCore
  swaps where it hands typed arrays to its own code. Float16 elements take the slow path in every
  tier either way.
- With the switch on, WebCore swaps at these edges: `AudioBuffer` filled from a decoded file
  (`decodeAudioData`) and its noise step, `AudioBufferSourceNode` reading the buffer while it
  renders, `OfflineAudioContext` writing its result, `ConvolverNode` taking the impulse response,
  `ScriptProcessorNode` handing its buffers to the page and taking them back, `WaveShaperNode`'s
  curve in and out, `BiquadFilterNode` and `IIRFilterNode` `getFrequencyResponse`,
  `AnalyserNode` `getFloatTimeDomainData` and `getFloatFrequencyData`, the `AudioWorkletProcessor`
  inputs, outputs and parameters, and `DOMMatrix` and `DOMMatrixReadOnly` from and to
  `Float32Array` and `Float64Array` (through `item` and `set`, which swap for everything that uses
  them). Left as they are: copies between two typed arrays (`copyFromChannel`, `copyToChannel`,
  `AudioBuffer` to `AudioBuffer`), which are in the same order on both sides; the byte getters
  (`getByteTimeDomainData`, `getByteFrequencyData`); `createPeriodicWave` and
  `setValueCurveAtTime`, which take a sequence the bindings read element by element; and every
  byte consumer (fetch, XHR, `Blob`, `TextDecoder`, `crypto`, MSE). `ImageData`'s Float16 storage
  isn't swapped: its setting (`CanvasPixelFormatEnabled`) is off in this build.
- A value stored with the switch on (IndexedDB) marks its version word, bit 7 of the minor
  version. Reading a value in the other order than it was written flips the elements of its
  typed array views, so it reads back as it was written. A buffer under views of different
  element sizes follows the first view. An engine from before the mark refuses a marked value.
- A subnormal result is 0 on the console, which fits the FPSCR's non-IEEE bit, so `Number.MIN_VALUE * 2` and
  `5e-324.toString(2)` differ from the Mac. Parsing and printing a subnormal literal still works.
- newlib's `pow` is one ulp off Apple's for some negative exponents, `10 ** -5` among them.
- Only the MorphOS guards the build needed, or that keep code away from MorphOS calls, cover the
  Wii U so far.
