// ClipRead against a long synthetic clip, a canceled clip and decoder failures.
#include "ClipRead.h"

#include <cassert>
#include <cstdio>

struct File {
    unsigned reads { 0 }, remaining { 100000 };
    std::string errorText;
    bool read(Biscotti::Media::Sample& sample)
    {
        ++reads;
        if (!remaining)
            return false;
        --remaining;
        sample.kind = remaining % 4 ? Biscotti::Media::Kind::Audio : Biscotti::Media::Kind::Video;
        sample.keyframe = true;
        return true;
    }
    const std::string& error() const { return errorText; }
};

struct Audio {
    bool failDecode { false }, failFlush { false };
    unsigned flushes { 0 };
    bool append(std::vector<Biscotti::Media::Pcm>& pcm)
    {
        assert(pcm.empty());
        pcm.push_back({ 48000, 2, 2, 0, { 1, -2, 3, -4 } });
        return !failDecode;
    }
    bool decode(const Biscotti::Media::Sample&, std::vector<Biscotti::Media::Pcm>& pcm) { return append(pcm); }
    bool flush(std::vector<Biscotti::Media::Pcm>& pcm) { ++flushes; append(pcm); return !failFlush; }
};

int main()
{
    MediaTest::ClipRead<File, Audio> reader;
    assert(!reader.step(3));
    assert(reader.file.reads == 3);
    while (!reader.step(8)) { }
    assert(reader.passed());
    assert(reader.audioSamples == 75000 && reader.videoSamples == 25000 && reader.keyframes == 25000);
    assert(reader.frames == 150002 && reader.rate == 48000 && reader.channels == 2 && reader.audio.flushes == 1);
    uint32_t sum = 0;
    for (unsigned i = 0; i < 75001; ++i) {
        for (int16_t value : { 1, -2, 3, -4 })
            sum = sum * 31 + static_cast<uint16_t>(value);
    }
    assert(reader.checksum == sum);
    reader.step(8);
    assert(reader.audio.flushes == 1);
    MediaTest::ClipRead<File, Audio> canceled;
    canceled.step(8);
    canceled.cancel();
    canceled.step(8);
    assert(canceled.file.reads == 8 && !canceled.passed() && !canceled.audio.flushes);
    MediaTest::ClipRead<File, Audio> failed;
    failed.file.remaining = 2;
    failed.audio.failDecode = true;
    assert(failed.step(8) && !failed.passed());
    MediaTest::ClipRead<File, Audio> flushFailed;
    flushFailed.file.remaining = 2;
    flushFailed.audio.failFlush = true;
    assert(flushFailed.step(8) && !flushFailed.passed());
    puts("clip-read-test: ok");
}
