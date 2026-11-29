// Mac check of SE_SF_DRUM_LP as SoundArchive renders it from the stock sound archive: one tied voice with
// no gap or new hit at a note boundary, and a loop that is whole wave loops long. Run from webkit/.
#include "SoundArchive.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace Present;

static int failures;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

static double windowDb(const std::vector<int16_t>& x, size_t start, size_t size)
{
    double sum = 0;
    for (size_t i = start; i < start + size; ++i)
        sum += static_cast<double>(x[i]) * x[i];
    return 20 * std::log10(std::max(std::sqrt(sum / size), 1e-9) / 32768);
}

int main(int argc, char** argv)
{
    std::ifstream file(argc > 1 ? argv[1] : "../reference/browser-ui/vendor/sound/wiiu_surf.bfsar", std::ios::binary);
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    CHECK(!data.empty());
    std::vector<RenderedSound> sounds;
    std::vector<std::string> skipped;
    std::string why;
    CHECK(renderSounds(data.data(), data.size(), { "SE_SF_DRUM_LP", "SE_SF_FAV_SET" }, sounds, skipped, why));
    CHECK(sounds.size() == 2 && skipped.empty());
    if (sounds.size() != 2)
        return 1;
    const RenderedSound& roll = sounds[0];
    const std::vector<int16_t>& x = roll.samples;

    // The roll jumps back to tick 300, frame 85714 at 32 kHz, and its wave repeats every 6472 frames from
    // there, so the sound ends a whole number of wave loops after the jump.
    CHECK(roll.rate == 32000);
    const size_t start = 85714;
    CHECK(x.size() == 241042);
    CHECK(x.size() > start && (x.size() - start) % 6472 == 0);
    // The other looping sequence sound stays what it was.
    CHECK(sounds[1].samples.size() == 63480);

    // The roll's own texture swings about 9 dB under and over its median. A fade to silence or a new hit
    // at a note boundary swings 15 dB or more.
    const size_t window = roll.rate / 100;
    std::vector<double> levels;
    for (size_t i = start; i + window < x.size(); i += window)
        levels.push_back(windowDb(x, i, window));
    std::vector<double> sorted = levels;
    std::sort(sorted.begin(), sorted.end());
    double typical = sorted[sorted.size() / 2];
    CHECK(sorted.front() > typical - 12);
    CHECK(sorted.back() < typical + 12);
    // The lead-in has no gap either.
    for (size_t i = 0; i + window < start; i += window)
        CHECK(windowDb(x, i, window) > typical - 12);

    // The wrap from the last frame to the loop start steps no more than the loop does anywhere else.
    int largest = 0;
    for (size_t i = start; i + 1 < x.size(); ++i)
        largest = std::max(largest, std::abs(x[i + 1] - x[i]));
    CHECK(std::abs(x[start] - x.back()) < largest);

    if (failures)
        return 1;
    std::printf("sound-roll-test: all passed\n");
    return 0;
}
