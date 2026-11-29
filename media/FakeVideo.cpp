// The fake codec in FakeVideo.h.

#include "FakeVideo.h"

#include "Demuxer.h"
#include "H264.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

namespace Media {

namespace {

// How far the pattern has moved at time, in luma samples: 240 a second.
int shift(double time)
{
    return static_cast<int>(std::floor(time * 240));
}

uint8_t band(int position)
{
    return (static_cast<unsigned>(position) >> 5) & 1 ? 96 : 160;
}

} // namespace

FakeCodec::FakeCodec()
    : FakeCodec(Options())
{
}

FakeCodec::FakeCodec(Options options)
    : m_options(options)
{
}

uint8_t FakeCodec::luma(int x, int y, double time)
{
    return static_cast<uint8_t>(static_cast<unsigned>(x + y - shift(time)) & 0xff);
}

uint8_t FakeCodec::cb(int, int y, double time)
{
    return band(y * 2 - shift(time));
}

uint8_t FakeCodec::cr(int x, int, double time)
{
    return band(x * 2 - shift(time));
}

double FakeCodec::timeIn(const uint8_t* luma)
{
    double time;
    memcpy(&time, luma, sizeof(time));
    return time;
}

bool FakeCodec::open(int width, int height)
{
    if (width < 8 || height <= 0)
        return false;
    m_width = width;
    m_height = height;
    size_t chroma = static_cast<size_t>((width + 1) / 2) * static_cast<size_t>((height + 1) / 2);
    m_planes[0].assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
    m_planes[1].assign(chroma, 128);
    m_planes[2].assign(chroma, 128);
    m_held.clear();
    m_drawn = false;
    m_draining = false;
    m_sent = 0;
    return true;
}

void FakeCodec::close()
{
    for (auto& plane : m_planes)
        plane = std::vector<uint8_t>();
    m_held.clear();
    m_drawn = false;
    m_width = m_height = 0;
}

int FakeCodec::send(const VodReader::Unit& unit)
{
    if (!m_width)
        return -1;
    auto began = std::chrono::steady_clock::now();
    PictureKind picture = kind(unit);
    m_held.push_back(unit.time);
    m_draining = false;
    ++m_sent;
    // The picture this unit lets out gets drawn now, inside the unit's decode time.
    if (!m_drawn && static_cast<int>(m_held.size()) > m_options.reorder)
        drawEarliest();
    auto wait = picture.type == 'B' ? m_options.decodeB : picture.type == 'P' ? m_options.decodeP : m_options.decodeI;
    // sleep_for runs over by a third on a busy Mac, so the last stretch yields instead.
    for (;;) {
        auto left = began + wait - std::chrono::steady_clock::now();
        if (left <= std::chrono::steady_clock::duration::zero())
            break;
        if (left > std::chrono::microseconds(1500))
            std::this_thread::sleep_for(left / 3);
        else
            std::this_thread::yield();
    }
    return 1;
}

bool FakeCodec::receive(YuvPicture& picture)
{
    if (!m_drawn && m_draining && !m_held.empty())
        drawEarliest();
    if (!m_drawn)
        return false;
    m_drawn = false;
    int chromaWidth = (m_width + 1) / 2;
    for (int plane = 0; plane < 3; ++plane) {
        picture.planes[plane] = m_planes[plane].data();
        picture.strides[plane] = plane ? chromaWidth : m_width;
    }
    picture.width = m_width;
    picture.height = m_height;
    picture.time = m_drawnTime;
    picture.interlaced = false;
    picture.topFieldFirst = false;
    return true;
}

void FakeCodec::drain()
{
    m_draining = true;
}

void FakeCodec::drawEarliest()
{
    auto earliest = std::min_element(m_held.begin(), m_held.end());
    m_drawnTime = *earliest;
    m_held.erase(earliest);
    draw(m_drawnTime);
    m_drawn = true;
}

PictureKind FakeCodec::kind(const VodReader::Unit& unit) const
{
    if (unit.pictureType || unit.videoCodec != VideoCodec::H264)
        return SoftwareCodec::kind(unit);
    return H264::pictureKind(unit.data.data(), unit.data.size());
}

void FakeCodec::draw(double time)
{
    // Row by row, since this runs for every picture.
    int moved = shift(time);
    for (int y = 0; y < m_height; ++y) {
        uint8_t* row = m_planes[0].data() + static_cast<size_t>(y) * m_width;
        unsigned value = static_cast<unsigned>(y - moved);
        for (int x = 0; x < m_width; ++x)
            row[x] = static_cast<uint8_t>(value + x);
    }
    memcpy(m_planes[0].data(), &time, sizeof(time));
    int chromaWidth = (m_width + 1) / 2;
    int chromaHeight = (m_height + 1) / 2;
    uint8_t* firstCr = m_planes[2].data();
    for (int x = 0; x < chromaWidth; ++x)
        firstCr[x] = cr(x, 0, time);
    for (int y = 0; y < chromaHeight; ++y) {
        memset(m_planes[1].data() + static_cast<size_t>(y) * chromaWidth, cb(0, y, time), chromaWidth);
        if (y)
            memcpy(firstCr + static_cast<size_t>(y) * chromaWidth, firstCr, chromaWidth);
    }
}

} // namespace Media
