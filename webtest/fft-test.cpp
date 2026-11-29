// Web Audio's FFT on the console, FFTWiiU over av_tx, against a plain DFT in double: the forward
// transform's packed bins, the inverse of a spectrum built by hand, and a round trip.

#include "FFTWiiU.h"

#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

using WebCore::FFTWiiU::Transforms;

static int failures;

static void check(bool ok, const char* what, unsigned size, double error)
{
    if (!ok) {
        std::printf("FAIL %s at size %u: error %g\n", what, size, error);
        ++failures;
    }
}

// Worst difference relative to the biggest value expected, so the bound doesn't depend on the size.
static double relativeError(const std::vector<double>& expected, const std::vector<float>& got)
{
    double peak = 1e-30, worst = 0;
    for (size_t i = 0; i < expected.size(); ++i) {
        peak = std::fmax(peak, std::fabs(expected[i]));
        worst = std::fmax(worst, std::fabs(expected[i] - got[i]));
    }
    return worst / peak;
}

static void checkForward(unsigned size, std::mt19937& random)
{
    std::uniform_real_distribution<float> sample(-1, 1);
    std::vector<float> input(size);
    for (auto& value : input)
        value = sample(random);

    unsigned half = size / 2;
    std::vector<double> expectedReal(half), expectedImag(half);
    for (unsigned k = 0; k <= half; ++k) {
        double re = 0, im = 0;
        for (unsigned n = 0; n < size; ++n) {
            double angle = -2 * M_PI * double(k) * n / size;
            re += input[n] * std::cos(angle);
            im += input[n] * std::sin(angle);
        }
        if (!k)
            expectedReal[0] = re;
        else if (k == half)
            expectedImag[0] = re;
        else {
            expectedReal[k] = re;
            expectedImag[k] = im;
        }
    }

    Transforms transforms(size);
    std::vector<float> real(half), imag(half);
    check(transforms.forward(input.data(), real.data(), imag.data()), "forward set up", size, 0);
    double error = std::fmax(relativeError(expectedReal, real), relativeError(expectedImag, imag));
    check(error < 1e-5, "forward against the DFT", size, error);
}

static void checkInverse(unsigned size, std::mt19937& random)
{
    std::uniform_real_distribution<float> bin(-1, 1);
    unsigned half = size / 2;
    std::vector<float> real(half), imag(half);
    for (unsigned k = 0; k < half; ++k) {
        real[k] = bin(random);
        imag[k] = bin(random);
    }

    // The full spectrum the packed one stands for, conjugate symmetric, and its inverse DFT over size.
    std::vector<double> expected(size);
    for (unsigned n = 0; n < size; ++n) {
        double sum = real[0] + imag[0] * (n % 2 ? -1 : 1);
        for (unsigned k = 1; k < half; ++k) {
            double angle = 2 * M_PI * double(k) * n / size;
            sum += 2 * (real[k] * std::cos(angle) - imag[k] * std::sin(angle));
        }
        expected[n] = sum / size;
    }

    Transforms transforms(size);
    std::vector<float> output(size);
    check(transforms.inverse(real.data(), imag.data(), output.data()), "inverse set up", size, 0);
    double error = relativeError(expected, output);
    check(error < 1e-5, "inverse against the DFT", size, error);
}

static void checkRoundTrip(unsigned size, std::mt19937& random)
{
    std::uniform_real_distribution<float> sample(-1, 1);
    std::vector<float> input(size);
    for (auto& value : input)
        value = sample(random);

    Transforms transforms(size);
    std::vector<float> real(size / 2), imag(size / 2), output(size);
    transforms.forward(input.data(), real.data(), imag.data());
    transforms.inverse(real.data(), imag.data(), output.data());
    std::vector<double> expected(input.begin(), input.end());
    double error = relativeError(expected, output);
    check(error < 1e-5, "round trip", size, error);
}

int main()
{
    std::mt19937 random(2026);
    for (unsigned size = 4; size <= 4096; size *= 2) {
        checkForward(size, random);
        checkInverse(size, random);
    }
    for (unsigned size = 4; size <= 32768; size *= 2)
        checkRoundTrip(size, random);
    if (failures)
        return 1;
    std::printf("fft-test: forward and inverse match the DFT up to 4096, round trips up to 32768\n");
    return 0;
}
