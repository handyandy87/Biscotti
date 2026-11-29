#include "config.h"

#if ENABLE(WEB_AUDIO)

#include "FFTFrame.h"

#include "FFTWiiU.h"
#include <wtf/StdLibExtras.h>

namespace WebCore {

static constexpr unsigned minFFTPow2Size = 2;
static constexpr unsigned maxFFTPow2Size = 24;

FFTFrame::FFTFrame(unsigned fftSize)
    : m_FFTSize(fftSize)
    , m_log2FFTSize(static_cast<unsigned>(log2(fftSize)))
    , m_transforms(std::make_unique<FFTWiiU::Transforms>(fftSize))
    , m_realData(fftSize / 2)
    , m_imagData(fftSize / 2)
{
    ASSERT(1u << m_log2FFTSize == m_FFTSize);
}

FFTFrame::FFTFrame()
    : m_FFTSize(0)
    , m_log2FFTSize(0)
{
}

FFTFrame::FFTFrame(const FFTFrame& frame)
    : m_FFTSize(frame.m_FFTSize)
    , m_log2FFTSize(frame.m_log2FFTSize)
    , m_transforms(std::make_unique<FFTWiiU::Transforms>(frame.m_FFTSize))
    , m_realData(frame.m_FFTSize / 2)
    , m_imagData(frame.m_FFTSize / 2)
{
    memcpySpan(m_realData.span(), frame.m_realData.span());
    memcpySpan(m_imagData.span(), frame.m_imagData.span());
}

FFTFrame::~FFTFrame() = default;

void FFTFrame::initialize()
{
}

// Out of memory for av_tx leaves the frame silent rather than stopping the app.
void FFTFrame::doFFT(std::span<const float> data)
{
    ASSERT(data.size() >= m_FFTSize);
    if (!m_transforms->forward(data.data(), m_realData.data(), m_imagData.data())) {
        m_realData.zero();
        m_imagData.zero();
    }
}

void FFTFrame::doInverseFFT(std::span<float> data)
{
    ASSERT(data.size() >= m_FFTSize);
    if (!m_transforms->inverse(m_realData.data(), m_imagData.data(), data.data()))
        zeroSpan(data.first(m_FFTSize));
}

int FFTFrame::minFFTSize()
{
    return 1 << minFFTPow2Size;
}

int FFTFrame::maxFFTSize()
{
    return 1 << maxFFTPow2Size;
}

} // namespace WebCore

#endif // ENABLE(WEB_AUDIO)
