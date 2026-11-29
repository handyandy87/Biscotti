// Walks the whole answer table for canPlayType, MediaSource.isTypeSupported and getSupportedTypes,
// with every FFmpeg decoder there, then the rows that change when the app's set leaves one out.
// A row that flips has to change this file in the PR that makes it play. Exits 1 on any mismatch.

#include "SupportAnswer.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

struct Row {
    const char* container;
    std::vector<std::string> codecs;
    const char* canPlay;
    bool mediaSource;
};

const char* name(Media::Support answer)
{
    return answer == Media::Support::Yes ? "probably" : answer == Media::Support::Maybe ? "maybe" : "";
}

bool everyDecoder(Media::AudioCodec)
{
    return true;
}

bool everyVideoDecoder(Media::VideoCodec)
{
    return true;
}

// A set with no video decoder, which leaves H.264 to the console's.
bool noVideoDecoder(Media::VideoCodec)
{
    return false;
}

// A set with AAC and MP3 but no AC-3 or E-AC-3.
bool noAc3(Media::AudioCodec codec)
{
    return codec != Media::AudioCodec::Ac3 && codec != Media::AudioCodec::Eac3;
}

// A set, or an app with PLAYER_AUDIO_FORMATS off, where Opus, FLAC and Vorbis have no decoder.
bool noFormats(Media::AudioCodec codec)
{
    return codec != Media::AudioCodec::Opus && codec != Media::AudioCodec::Flac && codec != Media::AudioCodec::Vorbis;
}

// Opus and Vorbis but no FLAC.
bool noFlac(Media::AudioCodec codec)
{
    return codec != Media::AudioCodec::Flac;
}

bool noMp3(Media::AudioCodec codec)
{
    return codec != Media::AudioCodec::Mp3;
}

int check(const std::vector<Row>& table, Media::DecoderLookup hasDecoder, Media::VideoLookup hasVideo, const char* set)
{
    int failures = 0;
    for (auto& row : table) {
        std::string label = row.container;
        for (auto& codec : row.codecs)
            label += " " + codec;
        std::string canPlay = name(Media::elementAnswer(row.container, row.codecs, hasDecoder, hasVideo));
        bool mediaSource = Media::mediaSourceAnswer(row.container, row.codecs) != Media::Support::No;
        if (canPlay != row.canPlay || mediaSource != row.mediaSource) {
            printf("FAIL %s, %s: canPlayType \"%s\" (want \"%s\"), isTypeSupported %d (want %d)\n", set, label.c_str(),
                canPlay.c_str(), row.canPlay, mediaSource, row.mediaSource);
            ++failures;
        }
    }
    return failures;
}

}

int main()
{
    const std::vector<Row> table = {
        // H.264 in Baseline, Main and High to level 4.2, with the AAC types.
        { "video/mp4", { "avc1.42E01E", "mp4a.40.2" }, "probably", true },
        { "video/mp4", { "avc1.4d401f", "mp4a.40.5" }, "probably", true },
        { "video/mp4", { "avc1.64002A", "mp4a.40.29" }, "probably", true },
        { "video/mp4", { "avc3.640028" }, "probably", true },
        { "video/mp4", { "AVC1.4D401F" }, "probably", true },
        { "video/mp4", { "Avc3.640028" }, "probably", true },
        // Only avc1 and avc3 take either case.
        { "audio/mp4", { "MP4A.40.2" }, "", false },
        { "audio/mp4", { "Mp4a.40.5" }, "", false },
        { "audio/mp4", { "AC-3" }, "", false },
        { "audio/mp4", { "EC-3" }, "", false },
        { "video/mp4", { "avc1.640033" }, "", false },
        { "video/mp4", { "avc1.4D" }, "", false },
        { "video/mp4", { "avc1.5A001E" }, "", false },
        { "video/mp4", { "avc1.zz001E" }, "", false },
        { "audio/mp4", { "mp4a.40.2" }, "probably", true },
        { "audio/mp4", { "mp4a.40" }, "probably", true },
        { "audio/x-m4a", { "mp4a.40.2" }, "probably", false },
        { "audio/aac", {}, "maybe", false },
        { "video/x-m4v", {}, "maybe", false },
        // No codecs: maybe, and the demuxer refuses video that isn't H.264.
        { "video/mp4", {}, "maybe", true },
        { "audio/mp4", {}, "maybe", true },
        // AC-3 and E-AC-3 play, but a MediaSource says no to them.
        { "audio/mp4", { "ac-3" }, "probably", false },
        { "audio/mp4", { "ec-3" }, "probably", false },
        // H.264 in a bare TS file opens where the set has the transport stream demuxer.
        { "video/mp2t", { "avc1.64002A", "ac-3" }, "probably", false },
        { "video/mp2t", { "avc1.4d401f", "ec-3" }, "probably", false },
        // Opus, Vorbis and FLAC play from a file, Ogg or MP4 or raw FLAC, and a MediaSource says no.
        { "audio/mp4", { "opus" }, "probably", false },
        { "audio/mp4", { "flac" }, "probably", false },
        { "audio/mp4", { "vorbis" }, "", false },
        { "audio/mp4", { "opus", "flac" }, "probably", false },
        { "audio/ogg", {}, "maybe", false },
        { "audio/ogg", { "vorbis" }, "probably", false },
        { "audio/ogg", { "opus" }, "probably", false },
        { "audio/ogg", { "flac" }, "probably", false },
        { "audio/ogg", { "vorbis", "opus" }, "probably", false },
        { "audio/ogg", { "speex" }, "", false },
        { "audio/ogg", { "theora", "vorbis" }, "", false },
        { "application/ogg", { "opus" }, "probably", false },
        { "audio/opus", {}, "probably", false },
        { "audio/opus", { "opus" }, "probably", false },
        { "audio/opus", { "vorbis" }, "", false },
        { "audio/flac", {}, "probably", false },
        { "audio/flac", { "flac" }, "probably", false },
        { "audio/x-flac", {}, "probably", false },
        { "audio/flac", { "opus" }, "", false },
        { "video/ogg", { "theora", "vorbis" }, "", false },
        // WebM isn't in, whatever it holds.
        { "audio/webm", { "opus" }, "", false },
        { "audio/webm", { "vorbis" }, "", false },
        { "video/webm", { "vp8" }, "", false },
        { "video/webm", { "vp9" }, "", false },
        { "video/webm", {}, "", false },
        { "video/mp4", { "vp09.00.10.08" }, "", false },
        { "video/mp4", { "vp8" }, "", false },
        { "video/mp4", { "av01.0.05M.08" }, "", false },
        { "video/mp4", { "hev1.1.6.L93.B0" }, "", false },
        { "video/mp4", { "hvc1.1.6.L93.B0" }, "", false },
        { "video/mp4", { "dvh1.05.06" }, "", false },
        { "video/mp4", { "avc1.64002A", "opus" }, "probably", false },
        { "video/mp4", { "avc1.64002A", "vorbis" }, "", false },
        { "video/mp4", { "avc1.64002A", "ac-3" }, "", false },
        { "video/mp4", { "avc1.64002A", "ec-3" }, "", false },
        // MP3 in MP4 plays from a file, never from a MediaSource.
        { "video/mp4", { "avc1.64002A", "mp4a.40.34" }, "probably", false },
        { "video/mp4", { "mp4a.40.34" }, "probably", false },
        { "audio/mp4", { "mp4a.40.34" }, "probably", false },
        { "audio/mp4", { "mp4a.6B" }, "probably", false },
        { "audio/mp4", { "mp4a.6b" }, "probably", false },
        { "audio/x-m4a", { "mp4a.69" }, "probably", false },
        { "audio/mp4", { "mp3" }, "", false },
        { "audio/mp4", { "mp4a.6C" }, "", false },
        { "video/mp4", { "mp4v.20.9" }, "", false },
        // MPEG-2 in MP4 isn't an answer, though the file would open.
        { "video/mp4", { "mp4v.61" }, "", false },
        { "audio/mpeg", {}, "probably", false },
        { "audio/mpeg", { "mp3" }, "probably", false },
        { "audio/mp3", {}, "probably", false },
        // MPEG-2 video in a program or transport stream, which avformat's own demuxers read. A
        // MediaSource takes fragmented MP4 only, so it says no to all of them.
        { "video/mpeg", {}, "maybe", false },
        { "video/mp2t", {}, "maybe", false },
        { "video/mpeg", { "mpeg2" }, "probably", false },
        { "video/mpeg", { "mp2v", "ac-3" }, "probably", false },
        { "video/mpeg", { "mp4v.61", "mp4a.40.2" }, "probably", false },
        { "video/mp2t", { "mp4v.60", "ec-3" }, "probably", false },
        { "video/mp2t", { "mpeg2", "ac-3" }, "probably", false },
        { "video/mp2t", { "MPEG2", "mp3" }, "", false },
        { "video/mp2t", { "mpeg2", "mp3" }, "probably", false },
        { "video/mp2t", { "mpeg2", "opus" }, "", false },
        { "video/mp2t", { "mp4v.65" }, "", false },
        { "video/mp2t", { "mp4a.40.2" }, "", false },
        { "video/mp2t", { "avc1.64002A", "mp4a.40.2" }, "probably", false },
        { "video/mp2t", { "avc1.4D401F", "mp4a.69" }, "probably", false },
        { "video/mp2t", { "mpeg2", "mp4a.6B" }, "probably", false },
        { "video/mpeg", { "avc1.64002A", "mp4a.40.2" }, "", false },
        { "video/mp2t", { "avc1.640033", "ac-3" }, "", false },
        { "video/mp2t", { "mpeg2", "avc1.64002A" }, "", false },
        // HLS the Router plays: the element says maybe, a MediaSource says no.
        { "application/vnd.apple.mpegurl", {}, "maybe", false },
        { "application/x-mpegurl", {}, "maybe", false },
        { "audio/mpegurl", {}, "maybe", false },
        { "audio/x-mpegurl", {}, "maybe", false },
        { "text/html", {}, "", false },
    };

    int failures = check(table, everyDecoder, everyVideoDecoder, "every decoder");

    const std::vector<Row> withoutAc3 = {
        { "audio/mp4", { "ac-3" }, "", false },
        { "audio/mp4", { "ec-3" }, "", false },
        { "audio/mpeg", {}, "probably", false },
        { "audio/mp4", { "mp4a.40.2" }, "probably", true },
        { "video/mp4", { "avc1.64002A", "mp4a.40.2" }, "probably", true },
    };
    failures += check(withoutAc3, noAc3, everyVideoDecoder, "no ac-3");

    const std::vector<Row> withoutFormats = {
        { "audio/mp4", { "opus" }, "", false },
        { "audio/mp4", { "flac" }, "", false },
        { "video/mp4", { "avc1.64002A", "opus" }, "", false },
        { "audio/ogg", {}, "", false },
        { "audio/ogg", { "vorbis" }, "", false },
        { "audio/ogg", { "opus" }, "", false },
        { "audio/opus", {}, "", false },
        { "audio/flac", {}, "", false },
        { "audio/x-flac", {}, "", false },
        { "audio/mp4", { "ac-3" }, "probably", false },
        { "audio/mpeg", {}, "probably", false },
        { "audio/mp4", { "mp4a.40.2" }, "probably", true },
    };
    failures += check(withoutFormats, noFormats, everyVideoDecoder, "no opus, flac or vorbis");

    const std::vector<Row> withoutFlac = {
        { "audio/ogg", {}, "maybe", false },
        { "audio/ogg", { "opus" }, "probably", false },
        { "audio/ogg", { "flac" }, "", false },
        { "audio/ogg", { "opus", "flac" }, "", false },
        { "audio/flac", {}, "", false },
        { "audio/mp4", { "flac" }, "", false },
        { "audio/mp4", { "opus" }, "probably", false },
    };
    failures += check(withoutFlac, noFlac, everyVideoDecoder, "no flac");

    const std::vector<Row> withoutMp3 = {
        { "audio/mpeg", {}, "", false },
        { "audio/mpeg", { "mp3" }, "", false },
        { "audio/mp3", {}, "", false },
        { "audio/mp4", { "ac-3" }, "probably", false },
        { "audio/mp4", { "mp4a.40.2" }, "probably", true },
        { "audio/mp4", { "mp4a.40.34" }, "", false },
        { "video/mp4", { "avc1.64002A", "mp4a.6B" }, "", false },
    };
    failures += check(withoutMp3, noMp3, everyVideoDecoder, "no mp3");

    const std::vector<Row> withoutVideo = {
        { "video/mpeg", {}, "", false },
        { "video/mp2t", {}, "", false },
        { "video/mp2t", { "mpeg2", "ac-3" }, "", false },
        { "video/mpeg", { "mp2v" }, "", false },
        { "video/mp4", { "avc1.64002A", "mp4a.40.2" }, "probably", true },
        { "audio/mp4", { "ac-3" }, "probably", false },
    };
    failures += check(withoutVideo, everyDecoder, noVideoDecoder, "no video decoder");

    const std::vector<std::string> types = { "video/mp4", "audio/mp4", "audio/x-m4a", "audio/aac", "audio/mpeg", "audio/mp3",
        "video/x-m4v", "application/vnd.apple.mpegurl", "application/x-mpegurl", "audio/mpegurl", "audio/x-mpegurl" };
    auto withMpeg2 = types;
    withMpeg2.push_back("video/mpeg");
    withMpeg2.push_back("video/mp2t");
    auto formats = types;
    for (auto type : { "audio/ogg", "application/ogg", "audio/opus", "audio/flac", "audio/x-flac" })
        formats.push_back(type);
    auto formatsAndMpeg2 = formats;
    formatsAndMpeg2.push_back("video/mpeg");
    formatsAndMpeg2.push_back("video/mp2t");
    auto withoutMpeg = formats;
    withoutMpeg.erase(withoutMpeg.begin() + 4, withoutMpeg.begin() + 6);
    auto withoutFlacTypes = types;
    for (auto type : { "audio/ogg", "application/ogg", "audio/opus" })
        withoutFlacTypes.push_back(type);
    struct List {
        const char* what;
        std::vector<std::string> got;
        const std::vector<std::string>& want;
    };
    for (auto& list : { List { "every decoder", Media::supportedTypes(everyDecoder, everyVideoDecoder), formatsAndMpeg2 },
             List { "every audio decoder and no MPEG-2", Media::supportedTypes(everyDecoder, noVideoDecoder), formats },
             List { "no Opus, FLAC or Vorbis", Media::supportedTypes(noFormats, everyVideoDecoder), withMpeg2 },
             List { "no Opus, FLAC or Vorbis and no MPEG-2", Media::supportedTypes(noFormats, noVideoDecoder), types },
             List { "no FLAC and no MPEG-2", Media::supportedTypes(noFlac, noVideoDecoder), withoutFlacTypes },
             List { "no mp3 and no MPEG-2", Media::supportedTypes(noMp3, noVideoDecoder), withoutMpeg } }) {
        if (list.got != list.want) {
            printf("FAIL getSupportedTypes with %s lists %zu types, want %zu\n", list.what, list.got.size(), list.want.size());
            ++failures;
        }
    }

    if (failures)
        printf("support-answer-test: %d failed\n", failures);
    else
        printf("support-answer-test: ok (%zu rows)\n", table.size() + withoutAc3.size() + withoutFormats.size() + withoutFlac.size() + withoutMp3.size() + withoutVideo.size());
    return failures ? 1 : 0;
}
