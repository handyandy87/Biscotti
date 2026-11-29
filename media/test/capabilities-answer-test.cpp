// Walks the rows of navigator.mediaCapabilities.decodingInfo: supported, smooth and power
// efficient for H.264 at each size and rate, MPEG-2, AAC, AC-3, MP3, HLS and the refusals. Exits 1
// on any mismatch.

#include "CapabilitiesAnswer.h"

#include <cstdio>

namespace {

bool everyDecoder(Media::AudioCodec) { return true; }
bool everyVideoDecoder(Media::VideoCodec) { return true; }
bool noDecoder(Media::AudioCodec) { return false; }
bool noVideoDecoder(Media::VideoCodec) { return false; }
// An app with PLAYER_AUDIO_FORMATS off, or a set without them: no Opus, FLAC or Vorbis decoder.
bool noFormatDecoder(Media::AudioCodec codec)
{
    return codec != Media::AudioCodec::Opus && codec != Media::AudioCodec::Flac && codec != Media::AudioCodec::Vorbis;
}

int failures;

void expect(const char* name, const Media::CapabilitiesAnswer& got, bool supported, bool smooth, bool power)
{
    if (got.supported == supported && got.smooth == smooth && got.powerEfficient == power)
        return;
    ++failures;
    std::printf("FAIL %s: got %d %d %d, want %d %d %d\n", name, got.supported, got.smooth, got.powerEfficient, supported, smooth, power);
}

Media::CapabilitiesRequest video(const char* container, const char* codec, unsigned w, unsigned h, double fps, bool mse = false)
{
    Media::CapabilitiesRequest r;
    r.mediaSource = mse;
    r.hasVideo = true;
    r.video = { container, {} };
    if (*codec)
        r.video.codecs.push_back(codec);
    r.width = w;
    r.height = h;
    r.framerate = fps;
    return r;
}

Media::CapabilitiesAnswer ask(const Media::CapabilitiesRequest& r)
{
    return Media::capabilitiesAnswer(r, everyDecoder, everyVideoDecoder);
}

} // namespace

int main()
{
    expect("720p60 high", ask(video("video/mp4", "avc1.64001f", 1280, 720, 60)), true, true, true);
    expect("1080p30 high", ask(video("video/mp4", "avc1.640028", 1920, 1080, 30)), true, true, true);
    expect("1080p60 high", ask(video("video/mp4", "avc1.64002a", 1920, 1080, 60)), true, false, true);
    expect("1080p60 mse", ask(video("video/mp4", "avc1.64002a", 1920, 1080, 60, true)), true, false, true);
    expect("level 5.1", ask(video("video/mp4", "avc1.640033", 1920, 1080, 30)), false, false, false);
    expect("720x1280 portrait", ask(video("video/mp4", "avc1.64001f", 720, 1280, 30)), true, true, true);
    expect("1080x1920 portrait", ask(video("video/mp4", "avc1.640028", 1080, 1920, 30)), false, false, false);
    expect("mpeg-2 720x1280", ask(video("video/mpeg", "mp2v", 720, 1280, 25)), false, false, false);
    expect("2160p", ask(video("video/mp4", "avc1.640028", 3840, 2160, 30)), false, false, false);
    expect("vp9", ask(video("video/webm", "vp09.00.10.08", 1280, 720, 30)), false, false, false);
    expect("hevc", ask(video("video/mp4", "hvc1.1.6.L93.B0", 1280, 720, 30)), false, false, false);
    expect("hls", ask(video("application/vnd.apple.mpegurl", "avc1.4d401f", 1280, 720, 30)), true, true, true);
    expect("hls mse", ask(video("application/vnd.apple.mpegurl", "avc1.4d401f", 1280, 720, 30, true)), false, false, false);

    Media::CapabilitiesRequest aac;
    aac.hasAudio = true;
    aac.audio = { "audio/mp4", { "mp4a.40.2" } };
    expect("aac", ask(aac), true, true, true);

    Media::CapabilitiesRequest ac3;
    ac3.hasAudio = true;
    ac3.audio = { "audio/mp4", { "ec-3" } };
    expect("ec-3 file", ask(ac3), true, true, true);
    expect("ec-3 no decoder", Media::capabilitiesAnswer(ac3, noDecoder, everyVideoDecoder), false, false, false);
    ac3.mediaSource = true;
    expect("ec-3 mse", ask(ac3), false, false, false);

    Media::CapabilitiesRequest both = video("video/mp4", "avc1.64001f", 1280, 720, 30);
    both.hasAudio = true;
    both.audio = { "audio/mp4", { "mp4a.40.2" } };
    expect("h264 and aac", ask(both), true, true, true);
    both.audio = { "audio/webm", { "opus" } };
    expect("h264 and opus", ask(both), false, false, false);

    expect("nothing", ask(Media::CapabilitiesRequest()), false, false, false);
    expect("mpeg-2 sd", ask(video("video/mpeg", "mp2v", 720, 576, 25)), true, true, false);
    expect("mpeg-2 1080i", ask(video("video/mp2t", "mpeg2", 1920, 1080, 30)), true, false, false);
    expect("mpeg-2 no decoder", Media::capabilitiesAnswer(video("video/mpeg", "mp2v", 720, 480, 30), everyDecoder, noVideoDecoder),
        false, false, false);
    expect("mpeg ts no codec", ask(video("video/mp2t", "", 1280, 720, 30)), true, false, false);
    expect("mp4 no codec", ask(video("video/mp4", "", 1280, 720, 30)), true, true, true);

    Media::CapabilitiesRequest mp3;
    mp3.hasAudio = true;
    mp3.audio = { "audio/mpeg", {} };
    expect("mp3", ask(mp3), true, true, true);
    expect("mp3 no decoder", Media::capabilitiesAnswer(mp3, noDecoder, everyVideoDecoder), false, false, false);
    Media::CapabilitiesRequest vorbis;
    vorbis.hasAudio = true;
    vorbis.audio = { "audio/ogg", { "vorbis" } };
    expect("vorbis", ask(vorbis), true, true, true);
    expect("vorbis formats off", Media::capabilitiesAnswer(vorbis, noFormatDecoder, everyVideoDecoder), false, false, false);
    Media::CapabilitiesRequest vorbisMp4;
    vorbisMp4.hasAudio = true;
    vorbisMp4.audio = { "audio/mp4", { "vorbis" } };
    expect("vorbis in mp4", ask(vorbisMp4), false, false, false);

    if (failures)
        return 1;
    std::printf("capabilities-answer-test: ok\n");
    return 0;
}
