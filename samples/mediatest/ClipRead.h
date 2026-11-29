// Reads a clip in batches and keeps PCM counts and a checksum, without retaining decoded audio.
#pragma once

#include "BiscottiMedia.h"

namespace MediaTest {

template<typename File, typename Audio>
class ClipRead {
public:
    File file;
    Audio audio;
    uint64_t audioSamples { 0 }, videoSamples { 0 }, keyframes { 0 }, failed { 0 }, frames { 0 };
    uint32_t checksum { 0 }, rate { 0 }, channels { 0 };

    // At most limit samples per frame; cancel() prevents another batch.
    bool step(unsigned limit)
    {
        for (unsigned i = 0; i < limit && !m_done; ++i) {
            Biscotti::Media::Sample sample;
            if (!file.read(sample)) {
                if (!file.error().empty() || !audio.flush(m_pcm))
                    ++failed;
                consume();
                m_done = true;
            } else if (sample.kind == Biscotti::Media::Kind::Video) {
                ++videoSamples;
                keyframes += sample.keyframe;
            } else {
                ++audioSamples;
                if (!audio.decode(sample, m_pcm))
                    ++failed;
                consume();
            }
        }
        return m_done;
    }

    void cancel() { m_canceled = m_done = true; m_pcm.clear(); }
    bool passed() const { return m_done && !m_canceled && !failed && audioSamples; }

private:
    void consume()
    {
        for (auto& out : m_pcm) {
            frames += out.frames;
            rate = out.sampleRate;
            channels = out.channels;
            for (int16_t value : out.samples)
                checksum = checksum * 31 + static_cast<uint16_t>(value);
        }
        m_pcm.clear();
    }

    std::vector<Biscotti::Media::Pcm> m_pcm;
    bool m_done { false }, m_canceled { false };
};

} // namespace MediaTest
