// The WebCore side of WEBKIT_TYPED_ARRAY_LE on the Mac: the copies TypedArrayStorageWiiU.h does
// for each boundary function, against byte fixtures built in the opposite of the host's order.
// make typedarray-boundary-test runs it.

#include "TypedArrayStorageWiiU.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace WebCore;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("FAIL line %d: %s\n", __LINE__, #condition);              \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

// Storage as JavaScriptCore keeps it with the switch on: each element's bytes reversed, done here
// one byte at a time so it doesn't lean on the header under test.
template<typename T>
static std::vector<T> swappedStorageOf(const std::vector<T>& values)
{
    std::vector<T> storage(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
        const unsigned char* from = reinterpret_cast<const unsigned char*>(&values[i]);
        unsigned char* to = reinterpret_cast<unsigned char*>(&storage[i]);
        for (size_t b = 0; b < sizeof(T); ++b)
            to[b] = from[sizeof(T) - 1 - b];
    }
    return storage;
}

template<typename T>
static bool sameBytes(const std::vector<T>& a, const std::vector<T>& b)
{
    return a.size() == b.size() && !memcmp(a.data(), b.data(), a.size() * sizeof(T));
}

template<typename T>
static std::span<const T> constSpan(const std::vector<T>& v) { return { v.data(), v.size() }; }

template<typename T>
static std::span<T> mutableSpan(std::vector<T>& v) { return { v.data(), v.size() }; }

static const std::vector<float> samples { 1.0f, -0.5f, 0.25f, -0.0f, 1e-30f, 0.75f, -1.0f, 3.5e-5f };

static void loadAndStore()
{
    unsigned char oneLittle[4] = { 0x00, 0x00, 0x80, 0x3f };
    unsigned char oneBig[4] = { 0x3f, 0x80, 0x00, 0x00 };
    bool hostLittle = [] { uint16_t one = 1; unsigned char first; memcpy(&first, &one, 1); return first == 1; }();
    const unsigned char* swappedOne = hostLittle ? oneBig : oneLittle;

    float stored;
    memcpy(&stored, swappedOne, 4);
    CHECK(loadFromTypedArrayStorage(&stored, true) == 1.0f);
    float back;
    storeToTypedArrayStorage(&back, 1.0f, true);
    CHECK(!memcmp(&back, swappedOne, 4));
    storeToTypedArrayStorage(&back, 1.0f, false);
    CHECK(back == 1.0f);

    double value = 1.5;
    auto storage = swappedStorageOf(std::vector<double> { value });
    CHECK(loadFromTypedArrayStorage(storage.data(), true) == value);
    uint16_t half = 0x3c00;
    auto halfStorage = swappedStorageOf(std::vector<uint16_t> { half });
    CHECK(loadFromTypedArrayStorage(halfStorage.data(), true) == half);

    unsigned char byte = 0xa5;
    unsigned char byteOut;
    storeToTypedArrayStorage(&byteOut, byte, true);
    CHECK(byteOut == 0xa5);
}

// AudioBuffer(AudioBus&): decodeAudioData and createFromAudioFileData fill the channel arrays.
static void audioBufferFromBus()
{
    std::vector<float> channel(samples.size());
    copyToTypedArrayStorage(mutableSpan(channel), constSpan(samples), true);
    CHECK(sameBytes(channel, swappedStorageOf(samples)));
    copyToTypedArrayStorage(mutableSpan(channel), constSpan(samples), false);
    CHECK(sameBytes(channel, samples));
}

// AudioBuffer::applyNoiseIfNeeded: flip, add noise to native floats, flip back.
static void audioBufferNoise()
{
    auto channel = swappedStorageOf(samples);
    flipTypedArrayStorageInPlace(mutableSpan(channel), true);
    for (auto& sample : channel)
        sample += 0.125f;
    flipTypedArrayStorageInPlace(mutableSpan(channel), true);
    std::vector<float> expected = samples;
    for (auto& sample : expected)
        sample += 0.125f;
    CHECK(sameBytes(channel, swappedStorageOf(expected)));
}

// AudioBufferSourceNode: the straight copy, the reversed and constant reads, and interpolation.
static void bufferSourceRender()
{
    auto source = swappedStorageOf(samples);
    std::vector<float> destination(samples.size() + 2, 9.0f);
    copyFromTypedArrayStorage(std::span<float>(destination).subspan(2, 4), constSpan(source).subspan(1, 4), true);
    CHECK(destination[0] == 9.0f && destination[1] == 9.0f);
    for (size_t i = 0; i < 4; ++i)
        CHECK(destination[2 + i] == samples[1 + i]);
    CHECK(destination[6] == 9.0f);

    float sample1 = loadFromTypedArrayStorage(&source[0], true);
    float sample2 = loadFromTypedArrayStorage(&source[1], true);
    CHECK(sample1 + 0.5f * (sample2 - sample1) == 0.25f);
}

// ScriptProcessorNode: native input copied out, flipped for JS; JS output flipped back.
static void scriptProcessor()
{
    std::vector<float> forJS = samples;
    flipTypedArrayStorageInPlace(mutableSpan(forJS), true);
    CHECK(sameBytes(forJS, swappedStorageOf(samples)));
    flipTypedArrayStorageInPlace(mutableSpan(forJS), true);
    CHECK(sameBytes(forJS, samples));
    flipTypedArrayStorageInPlace(mutableSpan(forJS), false);
    CHECK(sameBytes(forJS, samples));
}

// OfflineAudioDestinationNode: each render quantum lands at an offset in the result buffer.
static void offlineDestination()
{
    std::vector<float> target(12, 0.0f);
    copyToTypedArrayStorage(std::span<float>(target).subspan(4, 8), constSpan(samples), true);
    for (size_t i = 0; i < 4; ++i)
        CHECK(target[i] == 0.0f);
    std::vector<float> written(target.begin() + 4, target.end());
    CHECK(sameBytes(written, swappedStorageOf(samples)));
}

// ConvolverNode: the impulse response gets a native copy for Reverb.
static void convolver()
{
    auto impulse = swappedStorageOf(samples);
    std::vector<float> bus(samples.size());
    copyFromTypedArrayStorage(mutableSpan(bus), constSpan(impulse), true);
    CHECK(sameBytes(bus, samples));
}

// WaveShaperNode: options curve to storage, setter to a native copy, getter back to storage.
static void waveShaperCurve()
{
    std::vector<float> fromOptions(samples.size());
    copyToTypedArrayStorage(mutableSpan(fromOptions), constSpan(samples), true);
    std::vector<float> internal(samples.size());
    copyFromTypedArrayStorage(mutableSpan(internal), constSpan(fromOptions), true);
    CHECK(sameBytes(internal, samples));
    std::vector<float> forJS(samples.size());
    copyToTypedArrayStorage(mutableSpan(forJS), constSpan(internal), true);
    CHECK(sameBytes(forJS, fromOptions));
}

// BiquadFilterNode and IIRFilterNode getFrequencyResponse with frequencyHz and magResponse the
// same array, which native copies keep working.
static void frequencyResponse()
{
    std::vector<float> frequencies { 100.0f, 1000.0f, 10000.0f };
    auto shared = swappedStorageOf(frequencies);
    std::vector<float> nativeFrequencies(shared.size());
    copyFromTypedArrayStorage(mutableSpan(nativeFrequencies), constSpan(shared), true);
    std::vector<float> magnitudes(shared.size());
    for (size_t i = 0; i < shared.size(); ++i)
        magnitudes[i] = nativeFrequencies[i] / 2;
    copyToTypedArrayStorage(mutableSpan(shared), constSpan(magnitudes), true);
    CHECK(sameBytes(shared, swappedStorageOf(std::vector<float> { 50.0f, 500.0f, 5000.0f })));
}

// RealtimeAnalyser: getFloatFrequencyData writes then flips; getFloatTimeDomainData stores each.
static void analyser()
{
    std::vector<float> frequencyData = samples;
    flipTypedArrayStorageInPlace(std::span<float>(frequencyData).first(5), true);
    std::vector<float> expected = swappedStorageOf(samples);
    for (size_t i = 5; i < samples.size(); ++i)
        expected[i] = samples[i];
    CHECK(sameBytes(frequencyData, expected));

    std::vector<float> timeDomain(samples.size());
    for (size_t i = 0; i < samples.size(); ++i)
        storeToTypedArrayStorage(&timeDomain[i], samples[i], true);
    CHECK(sameBytes(timeDomain, swappedStorageOf(samples)));
}

// AudioWorkletProcessor: inputs and parameters to JS, outputs from JS.
static void audioWorklet()
{
    std::vector<float> jsInput(samples.size());
    copyToTypedArrayStorage(mutableSpan(jsInput), constSpan(samples).first(samples.size()), true);
    CHECK(sameBytes(jsInput, swappedStorageOf(samples)));
    std::vector<float> output(samples.size());
    copyFromTypedArrayStorage(mutableSpan(output), constSpan(jsInput), true);
    CHECK(sameBytes(output, samples));
    std::vector<float> shortOutput(3);
    copyFromTypedArrayStorage(mutableSpan(shortOutput), constSpan(jsInput), true);
    CHECK(shortOutput[2] == samples[2]);
}

// SerializedScriptValue: a value read in the other order has its views' bytes flipped.
static void serializedViews()
{
    std::vector<uint8_t> buffer { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    flipTypedArrayStorageBytes(std::span<uint8_t>(buffer).subspan(1, 8), 4);
    CHECK((buffer == std::vector<uint8_t> { 1, 5, 4, 3, 2, 9, 8, 7, 6 }));
    std::vector<uint8_t> partial { 1, 2, 3, 4, 5 };
    flipTypedArrayStorageBytes(std::span<uint8_t>(partial), 2);
    CHECK((partial == std::vector<uint8_t> { 2, 1, 4, 3, 5 }));
    std::vector<uint8_t> wide { 1, 2, 3, 4, 5, 6, 7, 8 };
    flipTypedArrayStorageBytes(std::span<uint8_t>(wide), 8);
    CHECK((wide == std::vector<uint8_t> { 8, 7, 6, 5, 4, 3, 2, 1 }));

    std::vector<double> written { 0.1, -2.5, 1e300 };
    auto bytes = swappedStorageOf(written);
    std::vector<uint8_t> raw(bytes.size() * 8);
    memcpy(raw.data(), bytes.data(), raw.size());
    flipTypedArrayStorageBytes(std::span<uint8_t>(raw), 8);
    std::vector<double> read(written.size());
    memcpy(read.data(), raw.data(), raw.size());
    CHECK(sameBytes(read, written));
}

static void versionMark()
{
    constexpr unsigned major = 15, minor = 3;
    unsigned plain = (minor << 24) | major;
    CHECK(typedArrayStorageVersionBitFor(false) == 0);
    CHECK(typedArrayStorageVersionBitFor(true) == 0x80000000u);
    CHECK(!typedArrayStorageVersionMarked(plain));

    unsigned marked = plain | typedArrayStorageVersionBitFor(true);
    CHECK(marked != plain);
    CHECK(typedArrayStorageVersionMarked(marked));
    CHECK(unmaskTypedArrayStorageVersion(marked) == plain);
    CHECK(unmaskTypedArrayStorageVersion(plain) == plain);

    CHECK((unmaskTypedArrayStorageVersion(marked) & 0x00FFFFFF) == major);
    CHECK((unmaskTypedArrayStorageVersion(marked) >> 24) == minor);
    CHECK((marked & 0x00FFFFFF) == major);
    CHECK((marked >> 24) == 0x80u + minor);

    unsigned currentMinor = 0;
    unsigned current = (currentMinor << 24) | major;
    unsigned markedCurrent = current | typedArrayStorageVersionBitFor(true);
    CHECK((markedCurrent >> 24) > currentMinor);
    CHECK((current >> 24) <= currentMinor);
}

static void partialTail()
{
    for (size_t elementSize : { 2, 4, 8 }) {
        std::vector<uint8_t> bytes(elementSize * 3 + elementSize - 1);
        for (size_t i = 0; i < bytes.size(); ++i)
            bytes[i] = static_cast<uint8_t>(i + 1);
        std::vector<uint8_t> expected = bytes;
        for (size_t e = 0; e < 3; ++e) {
            for (size_t b = 0; b < elementSize; ++b)
                expected[e * elementSize + b] = bytes[e * elementSize + elementSize - 1 - b];
        }
        flipTypedArrayStorageBytes(std::span<uint8_t>(bytes), elementSize);
        CHECK(bytes == expected);
        flipTypedArrayStorageBytes(std::span<uint8_t>(bytes), elementSize);
        CHECK(bytes[0] == 1);
    }
    std::vector<uint8_t> shorter { 1, 2, 3 };
    flipTypedArrayStorageBytes(std::span<uint8_t>(shorter), 4);
    CHECK(shorter == (std::vector<uint8_t> { 1, 2, 3 }));
}

int main()
{
    loadAndStore();
    audioBufferFromBus();
    audioBufferNoise();
    bufferSourceRender();
    scriptProcessor();
    offlineDestination();
    convolver();
    waveShaperCurve();
    frequencyResponse();
    analyser();
    audioWorklet();
    serializedViews();
    versionMark();
    partialTail();
    if (failures) {
        std::printf("typedarray-boundary-test: %d failures\n", failures);
        return 1;
    }
    std::printf("typedarray-boundary-test: all passed\n");
    return 0;
}
