// StreamPlayer on the Mac against holes in the audio's times, the way Twitch's stitched ads have
// them: an AAC frame now and then starts a frame or two after the one before ends, and every time
// is rounded to the millisecond. The frames come from a short tone, tone.aac, packed here into a
// transport stream of two segments with a VOD playlist, all in a temporary folder the player
// reads through file:// URLs. The decoder and AX are the stand-ins from fakes/, and the fake AX
// keeps what gets written to it.
//   audio-hole-test [--vod] [--tap] [--rate <r>] tone.aac
// Each hole has to come out as silence of its length at its place, and nothing else can: the
// millisecond rounding stays under the player's slack. --vod plays it through FfmpegBackend in
// place of StreamPlayer. --tap gives the player an AudioTap with a fake render thread reading it the
// way a page's Web Audio graph does: the voices have to go quiet, what the thread reads has to be
// what the voices got, in order, and the voices come back when the tap goes. --rate plays it at
// that playbackRate through FfmpegBackend: what's written, and each hole's place and length, come
// out divided by the rate, and the stream plays out in its length over the rate. Exits 1 on any
// failure.

#include "AudioTap.h"
#include "FakeAudio.h"
#include "FfmpegBackend.h"
#include "PlayerTuning.h"
#include "StreamPlayer.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

constexpr uint16_t kPmtPid = 0x1000;
constexpr uint16_t kAudioPid = 0x101;
constexpr int64_t kFrameTicks = 1920;
constexpr int kFrame = 1024;
// Frame index, and the frames missing in front of it.
constexpr std::pair<int, int> kHoles[] = { { 11, 1 }, { 25, 1 }, { 38, 2 } };
constexpr int kSecondSegment = 25;

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    failures += !ok;
}

uint32_t crc32(const std::vector<uint8_t>& bytes)
{
    uint32_t crc = 0xffffffff;
    for (uint8_t byte : bytes) {
        crc ^= static_cast<uint32_t>(byte) << 24;
        for (int bit = 0; bit < 8; ++bit)
            crc = crc & 0x80000000 ? (crc << 1) ^ 0x04c11db7 : crc << 1;
    }
    return crc;
}

class Muxer {
public:
    void section(uint16_t pid, std::vector<uint8_t> section)
    {
        uint32_t crc = crc32(section);
        for (int shift = 24; shift >= 0; shift -= 8)
            section.push_back(static_cast<uint8_t>(crc >> shift));
        section.insert(section.begin(), 0);
        section.resize(184, 0xff);
        packet(pid, true, section.data(), section.size());
    }

    void tables()
    {
        section(0, { 0x00, 0xb0, 13, 0x00, 0x01, 0xc1, 0x00, 0x00, 0x00, 0x01, 0xe0 | kPmtPid >> 8, kPmtPid & 0xff });
        section(kPmtPid, { 0x02, 0xb0, 18, 0x00, 0x01, 0xc1, 0x00, 0x00, 0xe0 | kAudioPid >> 8, kAudioPid & 0xff, 0xf0, 0x00,
            0x0f, 0xe0 | kAudioPid >> 8, kAudioPid & 0xff, 0xf0, 0x00 });
    }

    void pes(int64_t pts, const std::vector<uint8_t>& frame)
    {
        std::vector<uint8_t> pes = { 0x00, 0x00, 0x01, 0xc0, 0, 0, 0x80, 0x80, 0x05,
            static_cast<uint8_t>(0x21 | ((pts >> 29) & 0x0e)), static_cast<uint8_t>(pts >> 22),
            static_cast<uint8_t>((pts >> 14) | 1), static_cast<uint8_t>(pts >> 7), static_cast<uint8_t>((pts << 1) | 1) };
        size_t length = pes.size() - 6 + frame.size();
        pes[4] = static_cast<uint8_t>(length >> 8);
        pes[5] = static_cast<uint8_t>(length);
        pes.insert(pes.end(), frame.begin(), frame.end());
        for (size_t at = 0; at < pes.size(); at += 184)
            packet(kAudioPid, !at, pes.data() + at, std::min<size_t>(184, pes.size() - at));
    }

    std::vector<uint8_t> bytes;

private:
    // A short payload gets an adaptation field that stuffs the packet out to 188 bytes.
    void packet(uint16_t pid, bool start, const uint8_t* payload, size_t size)
    {
        uint8_t& counter = pid == kAudioPid ? m_audioCounter : pid ? m_pmtCounter : m_patCounter;
        bytes.push_back(0x47);
        bytes.push_back(static_cast<uint8_t>((start ? 0x40 : 0) | pid >> 8));
        bytes.push_back(static_cast<uint8_t>(pid));
        bytes.push_back(static_cast<uint8_t>((size < 184 ? 0x30 : 0x10) | (counter++ & 0x0f)));
        if (size < 184) {
            size_t field = 183 - size;
            bytes.push_back(static_cast<uint8_t>(field));
            if (field) {
                bytes.push_back(0x00);
                bytes.insert(bytes.end(), field - 1, 0xff);
            }
        }
        bytes.insert(bytes.end(), payload, payload + size);
    }

    uint8_t m_patCounter { 0 };
    uint8_t m_pmtCounter { 0 };
    uint8_t m_audioCounter { 0 };
};

bool writeFile(const std::string& path, const std::string& text)
{
    std::ofstream out(path, std::ios::binary);
    out << text;
    return static_cast<bool>(out);
}

void silentAudio(const std::string& base, const std::vector<std::vector<uint8_t>>& frames)
{
    using State = Biscotti::Player::State;
    using Media::PlayerTuning::kSilentUnits;
    // Keep the ADTS header but give the decoder only an end marker and padding.
    auto empty = frames.front();
    if (empty.size() <= 7) {
        check(false, "the first ADTS frame has a payload");
        return;
    }
    std::fill(empty.begin() + 7, empty.end(), 0);
    empty[7] = 0xe0;
    Media::StreamPlayer player(Media::StreamPlayer::Options { });
    for (bool recover : { false, true }) {
        Muxer muxer;
        muxer.tables();
        int64_t pts = 10 * 90000;
        auto add = [&](const std::vector<uint8_t>& frame) {
            muxer.pes(pts, frame);
            pts += kFrameTicks;
        };
        if (recover) {
            for (unsigned i = 0; i < kSilentUnits - 1; ++i)
                add(empty);
            add(frames.front());
        }
        for (unsigned i = 0; i < kSilentUnits; ++i)
            add(empty);
        if (recover) {
            for (size_t i = 1; i < frames.size(); ++i)
                add(frames[i]);
        }
        check(writeFile(base + "/zero.ts", std::string(muxer.bytes.begin(), muxer.bytes.end()))
                && writeFile(base + "/index.m3u8", "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXTINF:6,\nzero.ts\n"),
            "the live audio fixture is ready");
        FakeAudio::keep();
        player.load("file://" + base + "/index.m3u8", 0);
        player.play();
        for (int i = 0; i < 300 && player.status().state != State::Error && FakeAudio::written().size() <= 2 * kFrame; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        auto status = player.status();
        if (recover)
            check(status.state != State::Error && FakeAudio::written().size() > 2 * kFrame,
                "the next load starts just under the limit and plays past a run of empty frames");
        else
            check(status.state == State::Error && status.error.message == "the audio didn't decode",
                "audio with no decoded samples fails at the startup limit");
        player.unload();
    }
}

} // namespace

// Reads the tap the way AudioDestinationWiiU renders, four 128-frame quanta a wake at 48 kHz, 40 ms
// ahead of what plays, and keeps what it read as 16-bit, interleaved.
class RenderThread {
public:
    explicit RenderThread(Media::AudioTap& tap)
        : m_thread([this, &tap] { run(tap); })
    {
    }

    std::vector<int16_t> stop()
    {
        m_stop = true;
        m_thread.join();
        return m_heard;
    }

private:
    void run(Media::AudioTap& tap)
    {
        std::vector<float> left(128);
        std::vector<float> right(128);
        float* outputs[] = { left.data(), right.data() };
        auto next = std::chrono::steady_clock::now();
        while (!m_stop) {
            for (int quantum = 0; quantum < 4; ++quantum) {
                tap.read(outputs, 2, 128, 0.04);
                for (size_t frame = 0; frame < 128; ++frame) {
                    m_heard.push_back(static_cast<int16_t>(std::lrint(left[frame] * 32768.0f)));
                    m_heard.push_back(static_cast<int16_t>(std::lrint(right[frame] * 32768.0f)));
                }
            }
            next += std::chrono::microseconds(512 * 1000000 / 48000);
            std::this_thread::sleep_until(next);
        }
    }

    std::atomic<bool> m_stop { false };
    std::vector<int16_t> m_heard;
    std::thread m_thread;
};

int main(int argc, char** argv)
{
    bool vod = false;
    bool tapped = false;
    double rate = 1;
    int arg = 1;
    for (; arg < argc && argv[arg][0] == '-'; ++arg) {
        std::string flag = argv[arg];
        if (flag == "--vod")
            vod = true;
        else if (flag == "--tap")
            tapped = true;
        else if (flag == "--rate" && arg + 1 < argc) {
            rate = atof(argv[++arg]);
            vod = true;
        } else
            break;
    }
    if (arg + 1 != argc) {
        fprintf(stderr, "audio-hole-test [--vod] [--tap] [--rate <r>] tone.aac\n");
        return 2;
    }
    std::ifstream in(argv[arg], std::ios::binary);
    std::vector<uint8_t> adts((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::vector<uint8_t>> frames;
    for (size_t at = 0; at + 7 <= adts.size();) {
        size_t length = ((adts[at + 3] & 3) << 11) | (adts[at + 4] << 3) | (adts[at + 5] >> 5);
        if (adts[at] != 0xff || length < 7 || at + length > adts.size())
            break;
        frames.emplace_back(adts.begin() + at, adts.begin() + at + length);
        at += length;
    }
    check(frames.size() > 40, "the tone has more than 40 frames");
    if (failures)
        return 1;

    std::string base = std::filesystem::temp_directory_path() / "audio-hole-test-XXXXXX";
    if (!mkdtemp(base.data())) {
        perror("mkdtemp");
        return 1;
    }
    Muxer segments[2];
    int64_t start = 10 * 90000;
    int missing = 0;
    std::vector<std::pair<long, long>> expected;
    for (int index = 0; index < static_cast<int>(frames.size()); ++index) {
        auto& muxer = segments[index >= kSecondSegment];
        if (index == 0 || index == kSecondSegment)
            muxer.tables();
        for (auto& hole : kHoles) {
            if (hole.first == index) {
                expected.emplace_back(static_cast<long>(index + missing) * kFrame, hole.second * kFrame);
                missing += hole.second;
            }
        }
        int64_t exact = start + (index + missing) * kFrameTicks;
        muxer.pes((exact + 45) / 90 * 90, frames[index]);
    }
    double firstLength = kSecondSegment * 0.021333 + 0.021333;
    double secondLength = (frames.size() - kSecondSegment + 2) * 0.021333;
    char playlist[512];
    snprintf(playlist, sizeof(playlist),
        "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-PLAYLIST-TYPE:VOD\n"
        "#EXTINF:%.3f,\nzero.ts\n#EXTINF:%.3f,\none.ts\n#EXT-X-ENDLIST\n",
        firstLength, secondLength);
    std::string zero(segments[0].bytes.begin(), segments[0].bytes.end());
    std::string one(segments[1].bytes.begin(), segments[1].bytes.end());
    if (!writeFile(base + "/zero.ts", zero) || !writeFile(base + "/one.ts", one) || !writeFile(base + "/index.m3u8", playlist)) {
        perror("writing the stream");
        return 1;
    }

    FakeAudio::keep();
    auto log = [](const std::string& line) { printf("  player: %s\n", line.c_str()); };
    std::unique_ptr<Media::Backend> player;
    if (vod) {
        Media::FfmpegBackend::Options options;
        options.log = log;
        player = std::make_unique<Media::FfmpegBackend>(options);
    } else {
        Media::StreamPlayer::Options options;
        options.log = log;
        player = std::make_unique<Media::StreamPlayer>(options);
    }
    auto tap = std::make_shared<Media::AudioTap>();
    std::unique_ptr<RenderThread> render;
    if (tapped) {
        player->setAudioTap(tap);
        render = std::make_unique<RenderThread>(*tap);
    }
    if (rate != 1)
        player->setRate(rate);
    player->load("file://" + base + "/index.m3u8", 0);
    player->play();
    auto begin = std::chrono::steady_clock::now();
    auto state = Biscotti::Player::State::Idle;
    auto playingAt = begin;
    bool playing = false;
    while (std::chrono::steady_clock::now() - begin < std::chrono::seconds(15)) {
        state = player->status().state;
        if (state == Biscotti::Player::State::Playing && !playing) {
            playing = true;
            playingAt = std::chrono::steady_clock::now();
        }
        if (state == Biscotti::Player::State::Ended || state == Biscotti::Player::State::Error)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    double played = std::chrono::duration<double>(std::chrono::steady_clock::now() - playingAt).count();
    check(state == Biscotti::Player::State::Ended, "the player plays the stream to its end");
    if (rate != 1) {
        Media::Status status = player->mediaStatus();
        check(status.rate == rate && status.maxRate == 2, "the status says the rate plays, with 2 the most for sound alone");
        double length = static_cast<double>((frames.size() + missing) * kFrame) / 48000;
        printf("played for %.2f s, the stream is about %.2f s, %.2f s at the rate\n", played, length, length / rate);
        check(played < length / rate + 0.5 && played > length / rate * 0.6, "the stream plays out in its length over the rate");
    }
    std::vector<int16_t> pcm = FakeAudio::written();
    if (tapped) {
        std::vector<int16_t> heard = render->stop();
        check(FakeAudio::volume() == 0, "the voices go quiet while a graph has the audio");
        // The render thread starts 40 ms into what the voices got, so its first 256 frames of sound
        // find where it lines up, and from there every frame it read is the one the voices got, up
        // to where they ran out. A short read puts quiet in the middle of a window, so one that lines
        // up nowhere gives way to the next sound after quiet, within the first 4800 frames of sound.
        size_t heardFrames = heard.size() / 2;
        size_t keptFrames = pcm.size() / 2;
        auto quietAt = [&](size_t frame) { return !heard[frame * 2] && !heard[frame * 2 + 1]; };
        size_t heardFirst = 0;
        while (heardFirst < heardFrames && !heard[heardFirst * 2])
            ++heardFirst;
        size_t firstSound = heardFirst;
        constexpr size_t kWindow = 256;
        constexpr size_t kLineUp = 4800;
        size_t keptAt = keptFrames;
        while (heardFirst + kWindow <= heardFrames && heardFirst < firstSound + kLineUp) {
            for (size_t kept = 0; kept + kWindow <= keptFrames; ++kept) {
                if (std::equal(heard.begin() + heardFirst * 2, heard.begin() + (heardFirst + kWindow) * 2, pcm.begin() + kept * 2)) {
                    keptAt = kept;
                    break;
                }
            }
            if (keptAt < keptFrames)
                break;
            while (heardFirst < heardFrames && !quietAt(heardFirst))
                ++heardFirst;
            while (heardFirst < heardFrames && quietAt(heardFirst))
                ++heardFirst;
        }
        // The sound before the line-up is the voices' too: each run of it between quiet has to be
        // frames they got, in order, before the ones it lines up on.
        size_t before = 0;
        size_t beforeWrong = 0;
        size_t from = 0;
        for (size_t frame = firstSound; keptAt < keptFrames && frame < heardFirst;) {
            if (quietAt(frame)) {
                ++frame;
                continue;
            }
            size_t end = frame;
            while (end < heardFirst && !quietAt(end))
                ++end;
            bool found = false;
            for (size_t at = from; !found && at + (end - frame) <= keptAt; ++at) {
                found = std::equal(heard.begin() + frame * 2, heard.begin() + end * 2, pcm.begin() + at * 2);
                if (found)
                    from = at + (end - frame);
            }
            before += end - frame;
            beforeWrong += found ? 0 : end - frame;
            frame = end;
        }
        // Silence the reader put in for a hold or an underrun doesn't move it on. A render thread the
        // Mac starved jumps ahead, so a frame that isn't the next one has to start a run later on,
        // and each of those needs a jump the tap counted.
        auto sameAt = [&](size_t frame, size_t kept) {
            return heard[frame * 2] == pcm[kept * 2] && heard[frame * 2 + 1] == pcm[kept * 2 + 1];
        };
        constexpr size_t kRun = 32;
        size_t same = 0;
        size_t quiet = 0;
        size_t skips = 0;
        size_t differ = 0;
        size_t kept = keptAt;
        for (size_t frame = heardFirst; keptAt < keptFrames && frame < heardFrames && kept < keptFrames; ++frame) {
            if (sameAt(frame, kept)) {
                ++same;
                ++kept;
                continue;
            }
            if (!heard[frame * 2] && !heard[frame * 2 + 1]) {
                ++quiet;
                continue;
            }
            size_t run = std::min(kRun, heardFrames - frame);
            size_t to = kept + 1;
            for (; to + run <= keptFrames; ++to) {
                if (std::equal(heard.begin() + frame * 2, heard.begin() + (frame + run) * 2, pcm.begin() + to * 2))
                    break;
            }
            if (to + run > keptFrames) {
                ++differ;
                continue;
            }
            ++skips;
            kept = to + 1;
            ++same;
        }
        printf("tap: %zu frames read, lined up %zu frames into its sound at the voices' frame %zu, "
               "then %zu the same as the voices', %zu quiet, %zu skips ahead and %zu not, of %zu; %u jumps, %u holds, %u underruns\n",
            heardFrames, heardFirst - firstSound, keptAt, same, quiet, skips, differ, keptFrames, tap->jumps(), tap->holds(), tap->underruns());
        printf("tap: %zu frames of sound before the line-up, %zu of them not the voices'\n", before, beforeWrong);
        check(keptAt < 4800 && kept + 1024 >= keptFrames && skips <= tap->jumps() && same >= keptFrames * 90 / 100 && !differ
                && !beforeWrong,
            "the graph gets what the voices got, in order");
        player->setAudioTap(nullptr);
        auto asked = std::chrono::steady_clock::now();
        while (FakeAudio::volume() != 1 && std::chrono::steady_clock::now() - asked < std::chrono::seconds(2))
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        check(FakeAudio::volume() == 1, "the voices come back when the tap goes");
    }
    player.reset();
    size_t written = pcm.size() / 2;
    bool dry = false;
    for (size_t at : FakeAudio::underruns()) {
        printf("the fake AX ran dry at %zu\n", at);
        dry = dry || at < written;
    }
    check(!dry, "the fake AX only runs dry at the end");
    long total = std::lround(static_cast<double>((frames.size() + missing) * kFrame) / rate);
    printf("%zu frames written, %ld from the frames and holes\n", written, total);
    check(std::labs(static_cast<long>(written) - total) <= 96, "what's written is as long as the frames and the holes");

    // Runs of true silence past the encoder's start, which only a hole puts there.
    std::vector<std::pair<long, long>> runs;
    long run = -1;
    for (size_t frame = 0; frame <= written; ++frame) {
        bool silent = frame < written && !pcm[frame * 2] && !pcm[frame * 2 + 1];
        if (silent && run < 0)
            run = static_cast<long>(frame);
        else if (!silent && run >= 0) {
            if (static_cast<long>(frame) - run >= 64 / rate && run >= 3 * kFrame / rate)
                runs.emplace_back(run, static_cast<long>(frame) - run);
            run = -1;
        }
    }
    for (auto& found : runs)
        printf("silence of %ld frames at %ld\n", found.second, found.first);
    bool placed = runs.size() == expected.size();
    for (size_t index = 0; placed && index < runs.size(); ++index) {
        placed = std::labs(runs[index].first - std::lround(expected[index].first / rate)) <= 96
            && std::labs(runs[index].second - std::lround(expected[index].second / rate)) <= 96;
    }
    check(placed, "each hole comes out as silence of its length at its place, and nothing else does");

    if (!vod && !tapped)
        silentAudio(base, frames);
    unlink((base + "/zero.ts").c_str());
    unlink((base + "/one.ts").c_str());
    unlink((base + "/index.m3u8").c_str());
    rmdir(base.c_str());
    printf("%s\n", failures ? "FAIL" : "OK");
    return failures ? 1 : 0;
}
