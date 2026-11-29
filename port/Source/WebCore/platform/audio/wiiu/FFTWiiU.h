// A real FFT over FFmpeg's av_tx in the layout WebCore's FFTFrame keeps: size / 2 real and
// imaginary values, with the Nyquist bin's real part in imag[0], since neither the DC nor the
// Nyquist bin has an imaginary part. The forward transform isn't scaled and the inverse divides by
// the size, so inverse(forward(x)) gives x back. Plain C++, so the Mac checks it against a DFT.
//
// A Transforms is one frame's own and isn't safe to share between threads: av_tx contexts may
// keep scratch space. The contexts are made on first use, so a frame that only holds a kernel
// never makes the inverse one.

#pragma once

extern "C" {
#include <libavutil/tx.h>
}
#include <cstddef>
#include <vector>

namespace WebCore::FFTWiiU {

class Transforms {
public:
    explicit Transforms(unsigned size)
        : m_size(size)
    {
    }

    ~Transforms()
    {
        av_tx_uninit(&m_forward);
        av_tx_uninit(&m_inverse);
    }

    Transforms(const Transforms&) = delete;
    Transforms& operator=(const Transforms&) = delete;

    // input has size values, real and imag size / 2 each. False when av_tx can't be set up.
    bool forward(const float* input, float* real, float* imag)
    {
        if (!m_forward && !make(m_forward, m_forwardFn, false))
            return false;
        m_forwardFn(m_forward, m_complex.data(), const_cast<float*>(input), sizeof(float));
        unsigned half = m_size / 2;
        real[0] = m_complex[0].re;
        imag[0] = m_complex[half].re;
        for (unsigned i = 1; i < half; ++i) {
            real[i] = m_complex[i].re;
            imag[i] = m_complex[i].im;
        }
        return true;
    }

    // The other way, into size values of output.
    bool inverse(const float* real, const float* imag, float* output)
    {
        if (!m_inverse && !make(m_inverse, m_inverseFn, true))
            return false;
        unsigned half = m_size / 2;
        m_complex[0] = { real[0], 0 };
        m_complex[half] = { imag[0], 0 };
        for (unsigned i = 1; i < half; ++i)
            m_complex[i] = { real[i], imag[i] };
        m_inverseFn(m_inverse, output, m_complex.data(), sizeof(AVComplexFloat));
        return true;
    }

private:
    bool make(AVTXContext*& context, av_tx_fn& function, bool inverse)
    {
        float scale = inverse ? 1.0f / m_size : 1.0f;
        if (av_tx_init(&context, &function, AV_TX_FLOAT_RDFT, inverse, m_size, &scale, AV_TX_UNALIGNED) < 0)
            return false;
        m_complex.resize(m_size / 2 + 1);
        return true;
    }

    unsigned m_size;
    AVTXContext* m_forward { nullptr };
    AVTXContext* m_inverse { nullptr };
    av_tx_fn m_forwardFn { nullptr };
    av_tx_fn m_inverseFn { nullptr };
    std::vector<AVComplexFloat> m_complex;
};

} // namespace WebCore::FFTWiiU
