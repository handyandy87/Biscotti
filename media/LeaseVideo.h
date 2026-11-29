// The console's H.264 decoder behind VideoDecoder's calls, through a lease the player holds, which
// has to outlive this.
#pragma once

#include "HardwareH264.h"
#include "Screen.h"
#include "VideoDecoder.h"

namespace Media {

class LeaseVideo final : public VideoDecoder {
public:
    explicit LeaseVideo(HardwareH264::Lease& lease)
        : m_lease(lease)
    {
    }

    int setup(int width, int height, int slots, size_t maxUnit) override { return m_lease.setup(width, height, slots, maxUnit); }
    void cleanup() override { m_lease.cleanup(); }
    int decode(const VodReader::Unit& unit, int slot) override
    {
        return m_lease.decode(unit.data.data(), unit.data.size(), slot, unit.time);
    }
    int takeOutput(int* slot, double* time) override { return m_lease.takeOutput(slot, time); }
    void flush() override { m_lease.flush(); }

    bool picture(int slot, Present::VideoFrame& frame) override
    {
        yuv_texture_t* texture = m_lease.texture(slot);
        if (!texture)
            return false;
        frame.luma = &texture->yTex;
        frame.chroma = &texture->uvTex;
        frame.cr = nullptr;
        frame.format = Present::PictureFormat::Nv12;
        return true;
    }

private:
    HardwareH264::Lease& m_lease;
};

} // namespace Media
