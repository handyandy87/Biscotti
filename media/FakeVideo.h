// A software codec that decodes nothing: each unit's picture is a pattern drawn for the unit's
// time, a gray ramp that moves down and to the right with colored bands over it, and the time
// itself as a double in the first 8 bytes of the top row. Pictures are held back and come out in
// time order the way a decoder that reorders puts them out. It stands in for a real codec to run
// the software picture path, and the checks read the pattern back.
//
// PLAYER_FAKE_VIDEO=1 in env.txt makes FfmpegBackend send H.264 here instead of to the console's
// decoder.

#pragma once

#include "SoftwareVideo.h"

#include <chrono>
#include <cstdint>
#include <vector>

namespace Media {

class FakeCodec final : public SoftwareCodec {
public:
    struct Options {
        // Pictures held back, which is what a stream with B pictures makes a decoder hold.
        int reorder { 2 };
        // How long send() takes over each picture type, drawing included, for a codec slower than
        // the pictures come.
        std::chrono::microseconds decodeI { 0 };
        std::chrono::microseconds decodeP { 0 };
        std::chrono::microseconds decodeB { 0 };
    };

    FakeCodec();
    explicit FakeCodec(Options);

    // The pattern's samples at x, y for a picture at time.
    static uint8_t luma(int x, int y, double time);
    static uint8_t cb(int x, int y, double time);
    static uint8_t cr(int x, int y, double time);
    // The time a picture's luma was drawn for, from its top row.
    static double timeIn(const uint8_t* luma);

    const char* name() const override { return "fake"; }
    bool open(int width, int height) override;
    void close() override;
    int send(const VodReader::Unit&) override;
    bool receive(YuvPicture&) override;
    void drain() override;
    int held() const override { return static_cast<int>(m_held.size()) + m_drawn; }
    // The unit's own picture type, or for H.264 what its first slice says.
    PictureKind kind(const VodReader::Unit&) const override;

    // Units sent since open.
    unsigned sent() const { return m_sent; }

private:
    void draw(double time);
    void drawEarliest();

    Options m_options;
    int m_width { 0 };
    int m_height { 0 };
    std::vector<uint8_t> m_planes[3];
    // The times of the pictures not out yet, and the one drawn ready to come out.
    std::vector<double> m_held;
    bool m_drawn { false };
    double m_drawnTime { 0 };
    bool m_draining { false };
    unsigned m_sent { 0 };
};

} // namespace Media
