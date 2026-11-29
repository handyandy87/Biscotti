// Video decoded on the CPU, behind the same calls as the console's H.264 decoder. A SoftwareCodec
// turns units into YUV 4:2:0 pictures in its own memory, and each one gets copied into a slot of a
// PicturePool, whose planes the GPU draws from where they are.
//
// A unit that holds a picture keeps the slot it came with until a picture comes out. Pictures come
// out in the order they're shown, each into the oldest slot kept, so a codec that holds pictures
// back to reorder keeps as many slots as pictures. When the codec says it holds fewer than the
// slots kept, the unit's own slot goes straight back.

#pragma once

#include "DecodeStats.h"
#include "VideoDecoder.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gx2/texture.h>

namespace Media {

// A picture as a software decoder puts it out: Y, Cb and Cr planes of 8-bit samples, the two chroma
// planes at half size both ways, rounded up, with each row stride bytes after the one above it.
struct YuvPicture {
    const uint8_t* planes[3] { };
    int strides[3] { };
    int width { 0 };
    int height { 0 };
    double time { 0 };
    bool interlaced { false };
    bool topFieldFirst { false };
};

// One codec's software decoder. Every call comes from one thread at a time.
class SoftwareCodec {
public:
    virtual ~SoftwareCodec() = default;

    // For the log.
    virtual const char* name() const = 0;
    // For pictures of width by height. False when it can't.
    virtual bool open(int width, int height) = 0;
    virtual void close() = 0;
    // A unit in: 1 when it holds a picture that comes out of receive() in time, 0 when it holds
    // none, and negative when it didn't decode.
    virtual int send(const VodReader::Unit&) = 0;
    // The next picture out, in the order they're shown, which stays as it is until the next call.
    // False for none yet.
    virtual bool receive(YuvPicture&) = 0;
    // No more units: what's held back comes out of receive() next.
    virtual void drain() = 0;
    // Pictures sent that haven't come out yet.
    virtual int held() const = 0;
    // What a unit's picture is, without decoding it. The unit's own picture type by default.
    virtual PictureKind kind(const VodReader::Unit&) const;
    // Why the stream can't play at all, once a unit or a picture has shown it, or null. Every send
    // after that fails.
    virtual const char* refused() const { return nullptr; }
    // Drops the pictures held back and what later ones are predicted from, for a jump to a
    // keyframe. Pictures already out stay out.
    virtual void reset() { }
};

// The pictures a software decoder's output gets copied into, set aside for a stream's size at
// setup and given back at cleanup, from the default heap. Each has three planes as R8 textures,
// linear with GX2's pitch, the chroma planes at half size.
class PicturePool {
public:
    struct Plane {
        GX2Texture texture { };
        uint8_t* data { nullptr };
        // Bytes from one row to the next.
        int pitch { 0 };
        int width { 0 };
        int height { 0 };
    };

    struct Picture {
        Plane planes[3];
        double time { 0 };
        bool interlaced { false };
        bool topFieldFirst { false };
    };

    PicturePool() = default;
    ~PicturePool() { release(); }
    PicturePool(const PicturePool&) = delete;
    PicturePool& operator=(const PicturePool&) = delete;

    // count pictures of width by height, in one block. Gives back what it held first. False when
    // the heap has no room.
    bool allocate(int count, int width, int height);
    void release();
    int count() const { return m_count; }
    // What the block takes.
    size_t bytes() const { return m_bytes; }
    Picture& at(int index) { return m_pictures[index]; }
    const Picture& at(int index) const { return m_pictures[index]; }
    // Copies a decoder's picture into slot index, cropped to the pool's size, and flushes it out of
    // the CPU's cache for the GPU.
    void copy(int index, const YuvPicture&);

    // Blocks set aside and not given back yet, across every pool, for the checks.
    static int blocksHeld();

private:
    void* m_block { nullptr };
    size_t m_bytes { 0 };
    int m_count { 0 };
    std::unique_ptr<Picture[]> m_pictures;
};

class SoftwareVideo final : public VideoDecoder {
public:
    using Log = std::function<void(const std::string&)>;

    // log takes a line every DecodeStats::kPeriod while units go in.
    SoftwareVideo(std::unique_ptr<SoftwareCodec>, Log log);
    ~SoftwareVideo();

    const char* name() const { return m_codec->name(); }
    const PicturePool& pool() const { return m_pool; }

    int setup(int width, int height, int slots, size_t maxUnit) override;
    void cleanup() override;
    int decode(const VodReader::Unit&, int slot) override;
    int takeOutput(int* slot, double* time) override;
    void flush() override;
    bool picture(int slot, Present::VideoFrame&) override;
    PictureKind leftOut(const VodReader::Unit&) override;
    bool software() const override { return true; }
    const char* refused() const override { return m_codec->refused(); }
    void reset(std::vector<int>& given) override;

private:
    // Copies what the codec has put out into the slots kept, oldest first.
    void collect();

    std::unique_ptr<SoftwareCodec> m_codec;
    Log m_log;
    PicturePool m_pool;
    bool m_setUp { false };
    std::deque<int> m_kept;
    std::deque<std::pair<int, double>> m_out;
    DecodeStats m_stats;
    unsigned m_copies { 0 };
    double m_copyTotal { 0 };
    double m_copyWorst { 0 };
};

} // namespace Media
