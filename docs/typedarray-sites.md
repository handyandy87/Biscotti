# Typed array storage sites

With `WEBKIT_TYPED_ARRAY_LE=1` a 16, 32 or 64-bit typed array keeps its elements in the opposite of
the CPU's byte order. A native reader of that storage is right only if it goes through
`loadTypedArrayElement` / `storeTypedArrayElement` (JavaScriptCore) or a helper in
`port/Source/WebCore/platform/wiiu/TypedArrayStorageWiiU.h` (WebCore), or if it only moves bytes.
A raw element read gets wrong numbers and no Mac test fails, so `check-typedarray-sites.py` fails on a
new raw use.

I made the lists below on the pinned tree with `webkitty.patch` applied and `port/` laid over it:

    grep -rnE 'typedVector\(|typedSpan\(|typedMutableSpan|dataAs<' Source/JavaScriptCore Source/WebCore \
        --include='*.cpp' --include='*.h' --include='*.mm'
    grep -rnE '(Float32|Float64|Int16|Uint16|Int32|Uint32|BigInt64|BigUint64|Float16)Array' Source/WebCore \
        --include='*.cpp' --include='*.h' --include='*.mm'    # then data(), span(), mutableSpan(), vector()
    grep -rnE 'Float32Array::(create|tryCreate)\(' Source/WebCore    # producers: native data into storage
    grep -rn 'typedVector\|typedSpan' Source/JavaScriptCore | grep -v 'runtime/\(JSGeneric\|Atomics\|GenericTyped\)'

`dataAs<` has no use in either tree. `->vector()` on a typed array outside the typed-array files is
`JSDollarVM.cpp:2508` (a flush offset, no element read).

## What the guard covers

It scans the lines `webkitty.patch` adds and every source file under `port/`. A use passes when its line
names a swapping helper or has an entry in `typedarray-sites-allow.txt`. Upstream code the patch
doesn't touch isn't scanned, so the upstream sites below are an audit and not a check. 89 sites match the
first grep. `port/` has none.

## Element-reading sites

Every one of these is swapped.

| file | sites | how |
|---|---|---|
| `JSGenericTypedArrayViewInlines.h` | 11 | `getIndexQuicklyAsNativeValue` / `setIndexQuicklyToNativeValue` load and store through the helpers; `copyFrom*Array` take an element loop when swapped; sort decodes into a copy |
| `JSGenericTypedArrayViewPrototypeFunctions.h` | 16 | forEach, includes, indexOf, lastIndexOf use `loadTypedArrayElement`; fill stores through `storeTypedArrayElement` when swapped; map converts and stores; sort decodes; with stores the replacement |
| `AtomicsObject.cpp` | 7 | the `typedVector()` pointer goes to `func.swapped` when swapped; wait swaps the expected value; the store swaps |
| `WebAudio/AudioBuffer.cpp` | 10 | `copyToTypedArrayStorage`, `flipTypedArrayStorageInPlace` around noise injection |
| `WebAudio/AudioWorkletProcessor.cpp` | 5 | `copyToTypedArrayStorage` / `copyFromTypedArrayStorage` both ways |
| `WebAudio/AudioBufferSourceNode.cpp` | 1 | the span stays raw; `m_sourceSwapped` makes `readSample` and the copy swap |
| `WebAudio/RealtimeAnalyser.cpp` | 3 | `flipTypedArrayStorageInPlace`, `storeToTypedArrayStorage` |
| `WebAudio/WaveShaperNode.cpp` | 3 | the node holds a native copy; the setter and getter convert with the copy helpers |
| `WebAudio/OfflineAudioDestinationNode.cpp` | 1 | `copyToTypedArrayStorage` |
| `WebAudio/BiquadFilterNode.cpp`, `IIRFilterNode.cpp` | 8 | swapped runs go through native copies and return first |
| `WebAudio/ScriptProcessorNode.cpp` | 3 (`rawChannelData`) | the buffers are native; `flipChannelsForTypedArrayStorage` flips on the way to JS and back |
| `WebAudio/ConvolverNode.cpp` | 1 | swapped runs copy into a native bus |

`WaveShaperDSPKernel.cpp:97` reads the curve's `typedMutableSpan()` raw on the audio thread. That's the
node's own native copy (`WaveShaperNode::create` converts it), so it's fine, and the line isn't in the
patch.

## Gaps

None of these is compiled for the console, or reachable from a page. Each would read wrong
bytes if it were.

| file:line | what |
|---|---|
| `Modules/webaudio/PeriodicWave.cpp:60` | `PeriodicWave::create(float, Float32Array&, Float32Array&)` reads `real.typedSpan()` raw. Nothing calls it; the context creates a PeriodicWave from `PeriodicWaveOptions`, which the bindings read through JSC |
| `Modules/webxr/WebXRFrame.cpp:229`, `WebXRRigidTransform.cpp:138` | `Float32Array::create(native data)` fills storage without a swap. WebXR isn't built |
| `html/canvas/WebGLRenderingContextBase.cpp:1904, 4747`, `WebGL2RenderingContext.cpp:755, 2492` | the same, building arrays from native results. WebGL is off (`ENABLE_WEBGL OFF`) |
| `html/canvas/WebGLRenderingContextBase.cpp:3223` | a `Uint8Array` span, bytes. Fine either way |
| `Modules/WebGPU/GPU{Render,Compute}PassEncoder.cpp`, `GPURenderBundleEncoder.cpp` | `Uint32Array::typedSpan()` of dynamic offsets read raw. WebGPU is off (`ENABLE_WEBGPU OFF`) |

## Byte-only sites

These move or read bytes, whatever the order, and need no swap.

- `JSGenericTypedArrayViewConstructor.cpp:103, 236, 250` and `JSGenericTypedArrayViewPrototype.cpp:103,
  138, 221, 248, 256`: `Uint8Array` base64 and hex.
- `JSGenericTypedArrayViewInlines.h:239, 302`: the overlap check compares pointers, and the same-size
  `set` memmoves whole elements.
- `JSGenericTypedArrayViewPrototypeFunctions.h`: copyWithin memmoves elements, reverse and toReversed
  move whole elements, toSorted copies same-type elements before the swapped-aware sort.
- `AudioBuffer.cpp` copyFromChannel / copyToChannel / copy: both sides are typed array storage in the same order.
- `html/ImageDataArray.cpp:184`: `Uint8ClampedArray` items.
- `Modules/mediastream/RTCPeerConnection.cpp:1029`: a `Uint8Array` exponent. MediaStream is off.
- `AudioWorkletProcessor.cpp:242`: `zeroSpan`.
- `bindings/js/SerializedScriptValue.cpp:3879-3895`: `wrappedAs` rebuilds the view over the cloned
  buffer's bytes, which keep their order.

## Allowlist

`typedarray-sites-allow.txt` holds the patch lines that use a raw accessor without naming a helper:

- the Atomics pointer, whose swapped branch follows;
- the three `JSGenericTypedArrayViewInlines.h` `copyElements` lines, behind `if (!typedArrayStorageSwapped...)`;
- the flip-off tail of Biquad and IIR `getFrequencyResponse`;
- the Convolver span, which a swapped run copies into a native bus.

## What a check can't show

Nothing here builds the engine or runs a page. With the flip on, only a run on the console or a
JSC test with `WEBKIT_TYPED_ARRAY_LE=1` shows that the swapped branches compute right.
