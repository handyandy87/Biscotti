// Checks FfmpegBackend playing HLS whose audio comes from its own rendition playlist, through the
// real demuxers and AAC decoder, with media/test/fakes for the H.264 decoder and AX. The media is
// what make-alt-audio-fixtures.sh makes: video with no audio in its playlists, and the audio in
// playlists of its own. The masters are written here, and so is a packed audio rendition: the
// script's ADTS cut into segments behind ID3 timestamps. Most checks play in real time; the long one
// runs the fake AX ten times as fast to get through ten minutes.
//
//   alt-audio-backend-test <fixtures folder>

#include "FakeAudio.h"
#include "FakeDecoder.h"
#include "FfmpegBackend.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include <libavutil/aes.h>
#include <libavutil/mem.h>
}

namespace {

using Clock = std::chrono::steady_clock;
using State = Biscotti::Player::State;

const std::string kHost = "https://hls.test";

int failures = 0;

void check(bool ok, const std::string& what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
    if (!ok)
        ++failures;
}

std::vector<uint8_t> readFile(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

bool waitFor(const std::function<bool()>& done, double seconds)
{
    auto deadline = Clock::now() + std::chrono::duration<double>(seconds);
    while (Clock::now() < deadline) {
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}

// Answers https://hls.test/<path> from the fixtures folder, or from what's put in served first.
class FolderFetcher final : public Media::Fetcher {
public:
    explicit FolderFetcher(std::string folder)
        : m_folder(std::move(folder))
    {
    }

    std::map<std::string, std::vector<uint8_t>> served;
    std::set<std::string> missing;

    void serve(const std::string& path, const std::string& text) { served[path].assign(text.begin(), text.end()); }

    Media::Response get(const std::string& url, const std::atomic<bool>&) override
    {
        std::string path = url.compare(0, kHost.size(), kHost) ? url : url.substr(kHost.size());
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_requests.push_back(path);
        }
        Media::Response response;
        auto found = served.find(path);
        if (missing.count(path))
            response.status = 404;
        else if (found != served.end()) {
            response.status = 200;
            response.body = found->second;
        } else {
            response.body = readFile(m_folder + path);
            response.status = response.body.empty() ? 404 : 200;
        }
        return response;
    }

    unsigned count(const std::string& part)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return static_cast<unsigned>(
            std::count_if(m_requests.begin(), m_requests.end(), [&](const std::string& path) { return path.find(part) != std::string::npos; }));
    }

private:
    std::string m_folder;
    std::mutex m_lock;
    std::vector<std::string> m_requests;
};

// Pulls pictures the way the screen does and counts the new ones.
class Screen {
public:
    explicit Screen(Media::FfmpegBackend& backend)
        : m_backend(backend)
        , m_thread([this] { run(); })
    {
    }
    ~Screen()
    {
        m_stop = true;
        m_thread.join();
    }

    unsigned pictures() const { return m_pictures; }

private:
    void run()
    {
        int shown = -1;
        unsigned generation = 0;
        while (!m_stop) {
            Present::VideoFrame frame;
            if (m_backend.videoFrame(frame)) {
                int texture = FakeDecoder::index(frame.luma);
                unsigned now = FakeDecoder::generation(texture);
                if (texture != shown || now != generation)
                    ++m_pictures;
                shown = texture;
                generation = now;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
    }

    Media::FfmpegBackend& m_backend;
    std::atomic<bool> m_stop { false };
    std::atomic<unsigned> m_pictures { 0 };
    std::thread m_thread;
};

struct Log {
    std::mutex lock;
    std::vector<std::string> lines;

    Media::FfmpegBackend::Options options()
    {
        Media::FfmpegBackend::Options options;
        options.log = [this](const std::string& line) {
            std::lock_guard<std::mutex> locker(lock);
            lines.push_back(line);
            if (getenv("VOD_TEST_LOG"))
                printf("    backend: %s\n", line.c_str());
        };
        return options;
    }
    std::string with(const std::string& part)
    {
        std::lock_guard<std::mutex> locker(lock);
        for (auto& line : lines) {
            if (line.find(part) != std::string::npos)
                return line;
        }
        return { };
    }
    bool anyWith(const std::string& part) { return !with(part).empty(); }
};

// How far the pictures that went up since the last take were from the clock, on average and at
// worst, in seconds.
struct Sync {
    unsigned pictures { 0 };
    double average { 1e9 };
    double worst { 1e9 };
};

Sync takeSync(Media::FfmpegBackend& backend)
{
    auto counts = backend.takeCounts();
    Sync sync;
    sync.pictures = counts.offsets;
    if (counts.offsets) {
        sync.average = counts.offsetTotal / counts.offsets;
        sync.worst = counts.offsetWorst;
    }
    return sync;
}

// Seconds of sound written to the voices at the rate and channels the log gives, and its peak.
double soundSeconds(Log& log, int* peak)
{
    auto pcm = FakeAudio::written();
    *peak = 0;
    for (int16_t sample : pcm)
        *peak = std::max(*peak, std::abs(static_cast<int>(sample)));
    unsigned rate = 0;
    unsigned channels = 0;
    char name[8] = { };
    sscanf(log.with("PCM at").c_str(), "audio: %7s PCM at %u Hz, %u ch", name, &rate, &channels);
    return rate && channels ? static_cast<double>(pcm.size()) / channels / rate : 0;
}

std::string master(const std::string& folder, const std::string& audio, const std::vector<std::string>& videos)
{
    std::string text = "#EXTM3U\n#EXT-X-VERSION:7\n" + audio;
    for (auto& video : videos) {
        bool big = video.find("180") != std::string::npos;
        text += std::string("#EXT-X-STREAM-INF:BANDWIDTH=") + (big ? "120000" : "80000") + ",RESOLUTION=" + (big ? "320x180" : "160x90")
            + ",CODECS=\"avc1.4d400c,mp4a.40.2\",AUDIO=\"aac\"\n" + folder + video + ".m3u8\n";
    }
    return text;
}

// An ID3v2.4 tag with the PRIV frame HLS packed audio carries its time in, or with none when time
// is negative.
std::vector<uint8_t> id3Tag(int64_t time)
{
    static const char kOwner[] = "com.apple.streaming.transportStreamTimestamp";
    std::vector<uint8_t> frame;
    if (time >= 0) {
        uint32_t length = sizeof(kOwner) + 8;
        frame = { 'P', 'R', 'I', 'V', 0, 0, 0, static_cast<uint8_t>(length), 0, 0 };
        frame.insert(frame.end(), kOwner, kOwner + sizeof(kOwner));
        for (int shift = 56; shift >= 0; shift -= 8)
            frame.push_back(static_cast<uint8_t>(time >> shift));
    } else
        frame = { 'T', 'X', 'X', 'X', 0, 0, 0, 2, 0, 0, 3, 0 };
    std::vector<uint8_t> tag = { 'I', 'D', '3', 4, 0, 0, 0, 0, 0, static_cast<uint8_t>(frame.size()) };
    tag.insert(tag.end(), frame.begin(), frame.end());
    return tag;
}

// Serves /pen.m3u8: ten.aac's ADTS frames, 1024 samples at 32 kHz each, 63 to a segment, each
// segment behind an ID3 tag with its first frame's time on TS's 90 kHz clock. The times start at
// 1.4 s, where ffmpeg's TS puts ten's audio, so they line up with tv90. untimed names a segment whose
// tag has no time.
bool servePacked(FolderFetcher& fetcher, const std::string& folder, int untimed = -1)
{
    std::vector<uint8_t> adts = readFile(folder + "/ten.aac");
    std::vector<std::pair<size_t, size_t>> frames;
    for (size_t at = 0; at + 7 <= adts.size();) {
        size_t length = ((adts[at + 3] & 3) << 11) | (adts[at + 4] << 3) | (adts[at + 5] >> 5);
        if (adts[at] != 0xff || (adts[at + 1] & 0xf0) != 0xf0 || length < 7 || at + length > adts.size())
            return false;
        frames.push_back({ at, length });
        at += length;
    }
    const size_t kPerSegment = 63;
    std::string playlist = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:3\n#EXT-X-PLAYLIST-TYPE:VOD\n";
    int index = 0;
    for (size_t first = 0; first < frames.size(); first += kPerSegment, ++index) {
        size_t last = std::min(first + kPerSegment, frames.size()) - 1;
        std::vector<uint8_t> segment = id3Tag(index == untimed ? -1 : 126000 + static_cast<int64_t>(first) * 1024 * 90000 / 32000);
        segment.insert(segment.end(), adts.begin() + frames[first].first, adts.begin() + frames[last].first + frames[last].second);
        fetcher.served["/pen-" + std::to_string(index) + ".aac"] = segment;
        char entry[64];
        snprintf(entry, sizeof(entry), "#EXTINF:%.3f,\npen-%d.aac\n", (last - first + 1) * 1024 / 32000.0, index);
        playlist += entry;
    }
    fetcher.serve("/pen.m3u8", playlist + "#EXT-X-ENDLIST\n");
    return frames.size() > 100;
}

const std::string kPacked = "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"English\",DEFAULT=YES,URI=\"pen.m3u8\"\n";

const std::string kTwoLanguages
    = "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"English\",LANGUAGE=\"en\",DEFAULT=YES,AUTOSELECT=YES,CHANNELS=\"1\",URI=\"en.m3u8\"\n"
      "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"Deutsch\",LANGUAGE=\"de\",AUTOSELECT=YES,CHANNELS=\"1\",URI=\"de.m3u8\"\n";

// Plays a short master to its end, checking the sound, the pictures and how far apart they are.
void playsThrough(const std::string& folder, const std::string& title, const std::string& text,
    const std::function<void(FolderFetcher&)>& setup = nullptr, const std::string& logged = "", const std::string& never = "")
{
    printf("%s\n", title.c_str());
    auto fetcher = std::make_unique<FolderFetcher>(folder);
    fetcher->serve("/master.m3u8", text);
    if (setup)
        setup(*fetcher);
    Log log;
    auto backend = std::make_unique<Media::FfmpegBackend>(log.options(), std::move(fetcher), nullptr);
    auto screen = std::make_unique<Screen>(*backend);
    FakeAudio::keep();
    backend->load(kHost + "/master.m3u8", 0);
    backend->play();
    bool playing = waitFor([&] { return backend->status().state == State::Playing || backend->status().state == State::Error; }, 10);
    bool ended = waitFor([&] { return backend->status().state == State::Ended || backend->status().state == State::Error; }, 15);
    auto status = backend->status();
    auto media = backend->mediaStatus();
    auto sync = takeSync(*backend);
    unsigned pictures = screen->pictures();
    screen.reset();
    backend.reset();
    int peak = 0;
    double seconds = soundSeconds(log, &peak);
    printf("  %s, %.2f s long, %u pictures, %.2f s of sound (peak %d), pictures %.3f s from the clock on average, %.3f at worst\n",
        status.state == State::Error ? status.error.message.c_str() : "ok", status.duration, pictures, seconds, peak, sync.average,
        sync.worst);
    check(playing && status.state != State::Error, "plays");
    check(ended, "ends");
    check(media.hasAudio && media.hasVideo, "with sound and pictures");
    check(pictures >= 20, "the pictures go up");
    check(seconds > 3.5 && seconds < 4.6 && peak > 1000, "the rendition's sound reaches the voices, all of it");
    check(sync.average < 0.08 && sync.worst < 0.2, "pictures go up with the sound");
    if (!logged.empty())
        check(log.anyWith(logged), "the log says: " + logged);
    if (!never.empty())
        check(!log.anyWith(never), "and never says what it mustn't");
}

void switchTrack(const std::string& folder)
{
    printf("Switching audio track partway\n");
    auto fetcher = std::make_unique<FolderFetcher>(folder);
    fetcher->serve("/master.m3u8", master("", kTwoLanguages, { "v90" }));
    auto* served = fetcher.get();
    Log log;
    Media::FfmpegBackend backend(log.options(), std::move(fetcher), nullptr);
    Screen screen(backend);
    backend.load(kHost + "/master.m3u8", 0);
    backend.play();
    waitFor([&] { return backend.status().state == State::Playing; }, 10);
    waitFor([&] { return backend.status().currentTime > 1; }, 5);
    auto tracks = backend.audioTracks();
    check(tracks.renditions.size() == 2 && tracks.chosen == 0 && tracks.separate, "two tracks, English playing");
    double before = backend.status().currentTime;
    backend.setAudioTrack(1);
    bool back = waitFor([&] { return backend.status().state == State::Playing && served->count("/de.m3u8") > 0; }, 10);
    double after = backend.status().currentTime;
    tracks = backend.audioTracks();
    printf("  %.2f s before, %.2f s after\n", before, after);
    check(back && tracks.chosen == 1, "Deutsch plays");
    auto listed = backend.tracks();
    check(listed.size() == 2 && listed[1].kind == Media::TrackType::Audio && listed[1].language == "de" && listed[1].selected && !listed[0].selected,
        "the Backend's track list says the same, for a player's audio list");
    check(after > before - 0.5, "from about where English was");
    check(log.anyWith("hls audio: \"Deutsch\" (de), 1 ch of 2 in audio group \"aac\", asked for, from its own playlist"),
        "the log says what changed");
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 10);
    check(ended, "and plays to the end");
}

void missingRendition(const std::string& folder)
{
    printf("A rendition that's a 404\n");
    auto fetcher = std::make_unique<FolderFetcher>(folder);
    fetcher->serve("/master.m3u8", master("", kTwoLanguages, { "v90" }));
    fetcher->missing.insert("/en.m3u8");
    Log log;
    Media::FfmpegBackend backend(log.options(), std::move(fetcher), nullptr);
    Screen screen(backend);
    backend.load(kHost + "/master.m3u8", 0);
    backend.play();
    bool playing = waitFor([&] { return backend.status().state == State::Playing || backend.status().state == State::Error; }, 10);
    bool pictures = waitFor([&] { return screen.pictures() > 5; }, 5);
    auto status = backend.status();
    printf("  %s\n", status.state == State::Error ? status.error.message.c_str() : "no error");
    check(playing && status.state == State::Playing && pictures, "the variant plays alone");
    check(log.anyWith("hls audio: the audio rendition's playlist didn't load (HTTP 404), so the variant plays alone"), "and the log says why");
}

std::string hex(const uint8_t* bytes, size_t size)
{
    std::string text;
    char two[3];
    for (size_t index = 0; index < size; ++index) {
        snprintf(two, sizeof(two), "%02x", bytes[index]);
        text += two;
    }
    return text;
}

// AES-128-CBC with PKCS#7 padding, the way an HLS packager encrypts a segment.
std::vector<uint8_t> encrypt(const std::vector<uint8_t>& plain, const uint8_t* key, const uint8_t* iv)
{
    std::vector<uint8_t> data = plain;
    size_t pad = 16 - data.size() % 16;
    data.insert(data.end(), pad, static_cast<uint8_t>(pad));
    std::unique_ptr<AVAES, decltype(&av_free)> aes(av_aes_alloc(), &av_free);
    uint8_t chain[16];
    std::copy(iv, iv + 16, chain);
    av_aes_init(aes.get(), key, 128, 0);
    av_aes_crypt(aes.get(), data.data(), data.data(), static_cast<int>(data.size() / 16), chain, 0);
    return data;
}

void encrypted(const std::string& folder)
{
    // A key made up for this run and never kept.
    std::random_device random;
    uint8_t key[16];
    for (auto& byte : key)
        byte = static_cast<uint8_t>(random());
    uint8_t tagIv[16];
    for (auto& byte : tagIv)
        byte = static_cast<uint8_t>(random());
    std::string keyHex = hex(key, 16);
    auto setup = [&](FolderFetcher& fetcher) {
        fetcher.served["/aes.key"].assign(key, key + 16);
        // The video's IV comes from its tag, the audio's from each segment's sequence number.
        for (int index = 0; index < 2; ++index) {
            fetcher.served["/tv90-" + std::to_string(index) + ".ts"] = encrypt(readFile(folder + "/tv90-" + std::to_string(index) + ".ts"), key, tagIv);
        }
        for (int index = 0; index < 3; ++index) {
            uint8_t iv[16] = { };
            iv[15] = static_cast<uint8_t>(index);
            std::string name = "/ten-" + std::to_string(index) + ".ts";
            fetcher.served[name] = encrypt(readFile(folder + name), key, iv);
        }
        auto withKey = [](std::vector<uint8_t> bytes, const std::string& tag) {
            std::string text(bytes.begin(), bytes.end());
            size_t first = text.find("#EXTINF");
            return text.insert(first, tag + "\n");
        };
        fetcher.serve("/tv90-aes.m3u8", withKey(readFile(folder + "/tv90.m3u8"), "#EXT-X-KEY:METHOD=AES-128,URI=\"aes.key\",IV=0x" + hex(tagIv, 16)));
        fetcher.serve("/ten-aes.m3u8", withKey(readFile(folder + "/ten.m3u8"), "#EXT-X-KEY:METHOD=AES-128,URI=\"aes.key\""));
    };
    std::string audio = "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"English\",LANGUAGE=\"en\",DEFAULT=YES,URI=\"ten-aes.m3u8\"\n";
    playsThrough(folder, "AES-128 TS, video and audio under one key", master("", audio, { "tv90-aes" }), setup, "", keyHex);
}

// Ten minutes at ten times real speed, a variant switch each way and a seek, and how far the
// pictures sit from the clock early on and late.
void drift(const std::string& folder)
{
    printf("Ten minutes, two variant switches and a seek, at ten times real speed\n");
    auto fetcher = std::make_unique<FolderFetcher>(folder + "/long");
    std::string audio = "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"English\",LANGUAGE=\"en\",DEFAULT=YES,URI=\"en.m3u8\"\n";
    fetcher->serve("/master.m3u8", master("", audio, { "v90", "v180" }));
    Log log;
    auto options = log.options();
    options.maxHeight = 1080;
    auto backend = std::make_unique<Media::FfmpegBackend>(options, std::move(fetcher), nullptr);
    auto screen = std::make_unique<Screen>(*backend);
    FakeAudio::keep();
    backend->load(kHost + "/master.m3u8", 0);
    backend->setQuality(0);
    backend->play();
    bool playing = waitFor([&] { return backend->status().state == State::Playing; }, 10);
    FakeAudio::setSpeed(10);
    auto reach = [&](double seconds) {
        return waitFor([&] { return backend->status().currentTime >= seconds || backend->status().state == State::Error; }, 120);
    };
    // Each window's pictures from its first second to its last.
    auto window = [&](double from, double to) {
        reach(from);
        takeSync(*backend);
        reach(to);
        return takeSync(*backend);
    };
    Sync early = window(30, 110);
    reach(120);
    int first = backend->mediaStatus().videoHeight;
    backend->setQuality(1);
    Sync switched = window(150, 230);
    int second = backend->mediaStatus().videoHeight;
    backend->seek(300);
    reach(330);
    backend->setQuality(0);
    Sync sought = window(340, 450);
    int third = backend->mediaStatus().videoHeight;
    Sync late = window(500, 590);
    bool ended = waitFor([&] { return backend->status().state == State::Ended || backend->status().state == State::Error; }, 120);
    FakeAudio::setSpeed(1);
    auto status = backend->status();
    screen.reset();
    backend.reset();
    auto underruns = FakeAudio::underruns();

    printf("  %s, heights %d %d %d, %zu underruns; pictures from the clock on average and at worst: %.3f %.3f s (%u) at 30-110, "
           "%.3f %.3f (%u) at 150-230 after a switch, %.3f %.3f (%u) at 340-450 after a seek and a switch, %.3f %.3f (%u) at 500-590\n",
        status.state == State::Error ? status.error.message.c_str() : "ok", first, second, third, underruns.size(), early.average,
        early.worst, early.pictures, switched.average, switched.worst, switched.pictures, sought.average, sought.worst, sought.pictures,
        late.average, late.worst, late.pictures);
    check(playing && ended && status.state == State::Ended, "plays the ten minutes through");
    check(first != second && third == first && (first == 90 || first == 180) && (second == 90 || second == 180), "the variant switches land");
    check(early.pictures > 300 && late.pictures > 300 && switched.pictures > 300 && sought.pictures > 300, "with pictures all the way");
    // At ten times speed the screen's 4 ms pull is 0.04 s of media, so a picture can go up that late.
    check(early.average < 0.1, "pictures sit with the clock at the start");
    check(std::fabs(late.average - early.average) < 0.03, "and don't drift from it over ten minutes");
    check(std::fabs(switched.average - early.average) < 0.03, "or across a variant switch");
    check(std::fabs(sought.average - early.average) < 0.03, "or a seek and a switch back");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <fixtures folder>\n", argv[0]);
        return 2;
    }
    std::string folder = argv[1];
    if (readFile(folder + "/v90.m3u8").empty() || readFile(folder + "/long/en.m3u8").empty()) {
        fprintf(stderr, "no fixtures in %s; make-alt-audio-fixtures.sh makes them\n", folder.c_str());
        return 2;
    }

    playsThrough(folder, "fMP4 with EXT-X-MAP, two languages", master("", kTwoLanguages, { "v90", "v180" }), nullptr,
        "hls audio: \"English\" (en), 1 ch of 2 in audio group \"aac\", DEFAULT=YES, from its own playlist");
    playsThrough(folder, "TS, ADTS audio in TS",
        master("", "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"English\",DEFAULT=YES,URI=\"ten.m3u8\"\n", { "tv90" }));
    bool packed = true;
    playsThrough(folder, "TS, packed AAC with ID3 times", master("", kPacked, { "tv90" }),
        [&](FolderFetcher& fetcher) { packed = servePacked(fetcher, folder); }, "demux: packed audio (AAC): ID3 time 1.400 s");
    check(packed, "ten.aac cuts into packed segments");
    playsThrough(folder, "TS, packed AAC with a segment with no ID3 time", master("", kPacked, { "tv90" }),
        [&](FolderFetcher& fetcher) { servePacked(fetcher, folder, 1); }, "a segment with no ID3 time follows on at 3.416 s");
    switchTrack(folder);
    missingRendition(folder);
    encrypted(folder);
    drift(folder);

    if (failures) {
        printf("%d checks failed\n", failures);
        return 1;
    }
    printf("all separate audio backend checks passed\n");
    return 0;
}
