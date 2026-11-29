// What the browser answers to canPlayType, isTypeSupported and getSupportedTypes, as plain
// strings, so the Mac tests can walk the whole table. The container and codecs come in already
// split, container lower-cased. A row for a codec FFmpeg decodes also asks the lookup, since an
// app's FFmpeg set may leave that decoder out.

#pragma once

#include "Demuxer.h"

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace Media {

enum class Support { No, Maybe, Yes };

// Whether the app's FFmpeg has a decoder for the codec. The engine passes hasDecoder, which
// AudioDecoder.cpp defines, and the Mac test a stub.
using DecoderLookup = bool (*)(AudioCodec);
bool hasDecoder(AudioCodec);
// The same for video, which FfmpegVideo.cpp defines.
using VideoLookup = bool (*)(VideoCodec);
bool hasDecoder(VideoCodec);

inline bool asciiHex(const std::string& text, size_t at, unsigned& out)
{
    if (text.size() < at + 2)
        return false;
    out = 0;
    for (size_t index = at; index < at + 2; ++index) {
        char letter = text[index];
        unsigned digit;
        if (letter >= '0' && letter <= '9')
            digit = letter - '0';
        else if (letter >= 'a' && letter <= 'f')
            digit = letter - 'a' + 10;
        else if (letter >= 'A' && letter <= 'F')
            digit = letter - 'A' + 10;
        else
            return false;
        out = out * 16 + digit;
    }
    return true;
}

// avc1 or avc3 (either case) in Baseline, Main or High up to level 4.2, which the console's decoder
// takes up to 1920x1088, and AAC-LC, HE-AAC and HE-AACv2.
inline bool codecSupported(const std::string& codec)
{
    std::string head = codec.substr(0, 5);
    for (auto& letter : head) {
        if (letter >= 'A' && letter <= 'Z')
            letter += 'a' - 'A';
    }
    if (head == "avc1." || head == "avc3.") {
        unsigned profile, level;
        if (codec.size() < 11 || !asciiHex(codec, 5, profile) || !asciiHex(codec, 9, level))
            return false;
        return (profile == 0x42 || profile == 0x4D || profile == 0x64) && level <= 42;
    }
    return codec == "mp4a.40.2" || codec == "mp4a.40.5" || codec == "mp4a.40.29" || codec == "mp4a.40";
}

// AC-3 and E-AC-3, which FfmpegBackend plays from a file and StreamPlayer from HLS.
inline bool isSyncCodec(const std::string& codec, DecoderLookup hasDecoder)
{
    if (codec == "ac-3")
        return hasDecoder(AudioCodec::Ac3);
    if (codec == "ec-3")
        return hasDecoder(AudioCodec::Eac3);
    return false;
}

// Opus, FLAC and Vorbis as a codecs string writes them, when the app's FFmpeg set has the decoder and
// PLAYER_AUDIO_FORMATS has them on. FfmpegBackend plays them from a file, Ogg or raw FLAC or MP4,
// and an MP4 can't hold Vorbis here, so inMp4 leaves it out. A MediaSource doesn't take them.
inline bool isFormatCodec(const std::string& codec, DecoderLookup hasDecoder, bool inMp4 = false)
{
    if (codec == "opus")
        return hasDecoder(AudioCodec::Opus);
    if (codec == "flac")
        return hasDecoder(AudioCodec::Flac);
    return codec == "vorbis" && !inMp4 && hasDecoder(AudioCodec::Vorbis);
}

// MPEG audio as a codecs string writes it: mp3, or the MP4 object types for MPEG-1 audio (6B, 6b
// or 40.34) and MPEG-2 audio (69). All of them go to the MP3 decoder.
inline bool isMp3Codec(const std::string& codec)
{
    return codec == "mp3" || codec == "mp4a.40.34" || codec == "mp4a.6B" || codec == "mp4a.6b" || codec == "mp4a.69";
}

// MPEG-2 video in a program or transport stream: mp2v and mpeg2 as the names people write, and
// the MP4 object types for Main and Simple, which are MPEG-2 video (4:2:2 isn't).
inline bool isMpeg2Codec(const std::string& codec)
{
    return codec == "mp2v" || codec == "mpeg2" || codec == "mpeg-2" || codec == "mp4v.60" || codec == "mp4v.61";
}

// MPEG-2 files: a program stream, which a .mpg or .vob is, or a transport stream, which a recording
// off the air is, played by FfmpegBackend through avformat's own demuxers. Video is MPEG-2 from the
// set's decoder, or H.264 in a transport stream, and the sound is whichever of AAC, MPEG audio,
// AC-3 and E-AC-3 the set decodes.
inline bool isMpegContainer(const std::string& container)
{
    return container == "video/mpeg" || container == "video/mp2t";
}

// Ogg, which holds Opus, Vorbis and FLAC here, audio/opus being Ogg Opus, and a raw FLAC file.
inline bool isOggContainer(const std::string& container)
{
    return container == "audio/ogg" || container == "application/ogg" || container == "audio/opus";
}

inline bool isFlacContainer(const std::string& container)
{
    return container == "audio/flac" || container == "audio/x-flac";
}

inline bool isMp4Container(const std::string& container)
{
    return container == "video/mp4" || container == "audio/mp4" || container == "audio/x-m4a"
        || container == "audio/aac" || container == "video/x-m4v";
}

// The Router plays HLS itself, so sites that ask before loading hls.js take that path instead.
inline bool isHlsContainer(const std::string& container)
{
    return container == "application/vnd.apple.mpegurl" || container == "application/x-mpegurl"
        || container == "audio/mpegurl" || container == "audio/x-mpegurl";
}

// The types getSupportedTypes lists. audio/mpeg needs the MP3 decoder, the MPEG-2 types the MPEG-2
// one, and the Ogg and FLAC types the decoders for what they hold.
inline std::vector<std::string> supportedTypes(DecoderLookup hasDecoder, VideoLookup hasVideo)
{
    std::vector<std::string> types = { "video/mp4", "audio/mp4", "audio/x-m4a", "audio/aac", "audio/mpeg", "audio/mp3",
        "video/x-m4v", "application/vnd.apple.mpegurl", "application/x-mpegurl", "audio/mpegurl", "audio/x-mpegurl" };
    if (!hasDecoder(AudioCodec::Mp3))
        types.erase(types.begin() + 4, types.begin() + 6);
    bool opus = hasDecoder(AudioCodec::Opus);
    bool flac = hasDecoder(AudioCodec::Flac);
    if (opus || flac || hasDecoder(AudioCodec::Vorbis)) {
        types.push_back("audio/ogg");
        types.push_back("application/ogg");
    }
    if (opus)
        types.push_back("audio/opus");
    if (flac) {
        types.push_back("audio/flac");
        types.push_back("audio/x-flac");
    }
    if (hasVideo(VideoCodec::Mpeg2)) {
        types.push_back("video/mpeg");
        types.push_back("video/mp2t");
    }
    return types;
}

// A MediaSource takes fragmented MP4 only, with no HLS, which the Router plays itself. A type with
// no codecs may play, and the init segment says for sure (the demuxer refuses video that isn't H.264).
// AC-3 and E-AC-3 stay no here, since sites that see ec-3 supported send 5.1 E-AC-3 at a higher
// bitrate than the AAC they'd send otherwise. Opus and FLAC stay no too, until a MediaSource has
// been tried with them.
inline Support mediaSourceAnswer(const std::string& container, const std::vector<std::string>& codecs)
{
    if (container != "video/mp4" && container != "audio/mp4")
        return Support::No;
    if (codecs.empty())
        return Support::Maybe;
    for (auto& codec : codecs) {
        if (!codecSupported(codec))
            return Support::No;
    }
    return Support::Yes;
}

// canPlayType for an element's own file or stream.
inline Support elementAnswer(const std::string& container, const std::vector<std::string>& codecs, DecoderLookup hasDecoder, VideoLookup hasVideo)
{
    if (isHlsContainer(container))
        return Support::Maybe;
    // Ogg with Opus, Vorbis or FLAC, which FfmpegBackend plays through avformat's Ogg demuxer. With
    // no codecs it may, since Ogg can hold Theora or Speex too.
    if (isOggContainer(container)) {
        bool any = hasDecoder(AudioCodec::Opus) || hasDecoder(AudioCodec::Vorbis) || hasDecoder(AudioCodec::Flac);
        if (!any)
            return Support::No;
        if (codecs.empty())
            return container == "audio/opus" && hasDecoder(AudioCodec::Opus) ? Support::Yes : Support::Maybe;
        for (auto& codec : codecs) {
            if (!isFormatCodec(codec, hasDecoder) || (container == "audio/opus" && codec != "opus"))
                return Support::No;
        }
        return Support::Yes;
    }
    // A raw FLAC file.
    if (isFlacContainer(container)) {
        bool flac = codecs.empty() || (codecs.size() == 1 && codecs[0] == "flac");
        return flac && hasDecoder(AudioCodec::Flac) ? Support::Yes : Support::No;
    }
    // An MP3 file, which FfmpegBackend plays.
    if (container == "audio/mpeg" || container == "audio/mp3") {
        bool mp3 = codecs.empty() || (codecs.size() == 1 && codecs[0] == "mp3");
        return mp3 && hasDecoder(AudioCodec::Mp3) ? Support::Yes : Support::No;
    }
    // MPEG-2 video in a program or transport stream, or H.264 in a transport stream, which comes
    // out Annex B. The MPEG-2 decoder stands for the sets that link both demuxers. MPEG audio's
    // Layers I, II and III all go to the MP3 decoder.
    if (isMpegContainer(container)) {
        if (!hasVideo(VideoCodec::Mpeg2))
            return Support::No;
        if (codecs.empty())
            return Support::Maybe;
        bool mpeg2 = false;
        bool h264 = false;
        for (auto& codec : codecs) {
            bool avc = codec.size() > 5 && (!codec.compare(0, 5, "avc1.") || !codec.compare(0, 5, "avc3."));
            if (isMpeg2Codec(codec))
                mpeg2 = true;
            else if (avc && container == "video/mp2t" && codecSupported(codec))
                h264 = true;
            else if (codec == "mp4a.40.2" || codec == "mp4a.40.5" || codec == "mp4a.40.29" || codec == "mp4a.40")
                continue;
            else if (!(isMp3Codec(codec) && hasDecoder(AudioCodec::Mp3))
                && !isSyncCodec(codec, hasDecoder))
                return Support::No;
        }
        return mpeg2 != h264 ? Support::Yes : Support::No;
    }
    // MP3, Opus and FLAC in MP4 play from a file, so they're yes here, but a MediaSource stays AAC only.
    if (!isMp4Container(container))
        return Support::No;
    if (codecs.empty())
        return Support::Maybe;
    for (auto& codec : codecs) {
        if (isMp3Codec(codec) && codec != "mp3" && hasDecoder(AudioCodec::Mp3))
            continue;
        bool formats = (container == "audio/mp4" || container == "video/mp4") && isFormatCodec(codec, hasDecoder, true);
        if (!codecSupported(codec) && !formats && !(container == "audio/mp4" && isSyncCodec(codec, hasDecoder)))
            return Support::No;
    }
    return Support::Yes;
}

} // namespace Media
