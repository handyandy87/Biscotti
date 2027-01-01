// A backend for the Router's checks that plays nothing and writes down each call it gets, with
// the probe its load came with. The record outlives the backend, so a check can see it made and
// destroyed.

#pragma once

#include "Backend.h"
#include "PlaybackRate.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace Media {

class FakeBackend final : public Backend, private SampleSink {
public:
    struct Record {
        // "<name> <call> <arguments>", in the order they came.
        std::vector<std::string> calls;
        Probe probe;
        // What videoFrame() says, for every backend made from here on.
        bool picture { false };
        // Seeks don't land while it's set, and all of them land at the next mediaStatus() after.
        bool holdSeeks { false };
        // A load stays Loading while it's set, through a play() or a pause(), and finishes at the
        // next mediaStatus() after.
        bool holdLoads { false };
        // For a load that isn't HLS, which has no segments to add up.
        double fileDuration { 0 };
        bool video { true };
        bool audio { true };
        unsigned width { 0 };
        unsigned height { 0 };
        // A load after this fails with it as the HTTP status, 0 for a demuxer's error.
        int failStatus { -1 };
        // The next mediaStatus() finds it played to the end.
        bool end { false };
        // status() reports a playing load as Buffering.
        bool buffering { false };
        // A pushed load's readyForMore.
        bool pushReady { true };
        // The most an on-demand load plays at. Live plays at 1.
        double maxRate { 1 };
        // The variants a started load reports, with the first playing.
        std::vector<Quality> qualities;
        // What tracks() lists, the selected one following selectTrack().
        std::vector<TrackInfo> tracks;
        std::vector<TextTrack> textTracks;
        std::vector<TextCue> cues;
        // setQuality() takes no pick, the way a backend with no variants to pick from doesn't.
        bool refuseQuality { false };
    };

    FakeBackend(const std::string& name, Record& record)
        : m_name(name)
        , m_record(record)
    {
        note("made");
    }

    ~FakeBackend() { note("destroyed"); }

    void loadProbed(const std::string& url, double startTime, const Probe& probe) override
    {
        m_record.probe = probe;
        note("load " + url + " " + number(startTime) + " probed");
        started(startTime, probe);
    }

    void load(const std::string& url, double startTime) override
    {
        note("load " + url + " " + number(startTime));
        started(startTime, Probe());
    }

    SampleSink* loadSamples(const std::string& url) override
    {
        note("load " + url + " pushed");
        started(0, Probe());
        return this;
    }

    void unload() override
    {
        note("unload");
        m_status = Status();
    }

    void play() override
    {
        note("play");
        m_status.paused = false;
        if (!m_holding)
            m_status.state = State::Playing;
    }

    void pause() override
    {
        note("pause");
        m_status.paused = true;
        if (!m_holding)
            m_status.state = State::Paused;
    }

    void seek(double seconds) override
    {
        note("seek " + number(seconds));
        m_status.currentTime = seconds;
        ++m_seeksAsked;
    }

    bool setQuality(int index) override
    {
        note("quality " + std::to_string(index));
        if (m_record.refuseQuality)
            return false;
        m_status.quality = index;
        m_status.autoQuality = index < 0;
        return true;
    }

    void setVolume(double volume) override
    {
        note("volume " + number(volume));
        m_status.volume = volume;
    }

    void setRate(double rate) override
    {
        note("rate " + number(rate));
        m_rate = rate;
    }

    void setMuted(bool muted) override
    {
        note(muted ? "muted" : "unmuted");
        m_status.muted = muted;
    }

    void setAudioTap(std::shared_ptr<AudioTap> tap) override { note(tap ? "tapped" : "untapped"); }
    void setMetadataOnly(bool on) override { note(on ? "metadata only" : "reads on"); }

    Status status() override
    {
        Status status = m_status;
        if (m_record.buffering && status.state == State::Playing)
            status.state = State::Buffering;
        return status;
    }

    // Ready, Paused and Playing count as a picture up.
    Media::Status mediaStatus() override
    {
        if (m_holding && !m_record.holdLoads) {
            m_holding = false;
            started(m_heldStart, m_heldProbe);
        }
        if (m_record.end && m_status.state != State::Idle) {
            m_status.state = State::Ended;
            m_status.paused = true;
            m_status.currentTime = m_status.duration;
        }
        Media::Status status = Backend::mediaStatus();
        bool loaded = m_status.state != State::Idle && m_status.state != State::Error;
        status.hasVideo = loaded && m_record.video;
        status.hasAudio = loaded && m_record.audio;
        if (!status.live && m_status.duration > 0)
            status.seekable.push_back({ 0, m_status.duration });
        status.presenting = m_status.state == State::Ready || m_status.state == State::Paused
            || m_status.state == State::Playing;
        if (!m_record.holdSeeks)
            m_seeksLanded = m_seeksAsked;
        status.seekGeneration = m_seeksLanded;
        status.maxRate = status.live ? 0 : m_record.maxRate;
        status.rate = rateToPlay(m_rate, status.maxRate);
        return status;
    }

    bool videoFrame(Present::VideoFrame&) override { return m_record.picture; }

    void foregroundReleased() override { note("released"); }
    void foregroundAcquired() override { note("acquired"); }

    void selectTrack(TrackType kind, int id) override
    {
        note(std::string("track ") + (kind == TrackType::Audio ? "audio " : "text ") + std::to_string(id));
        for (auto& track : m_record.tracks) {
            if (track.kind == kind)
                track.selected = track.id == id;
        }
    }

    std::vector<TrackInfo> tracks() override { return m_record.tracks; }
    std::vector<TextTrack> textTracks() override { return m_record.textTracks; }
    std::vector<TextCue> takeTextCues() override
    {
        std::vector<TextCue> cues;
        cues.swap(m_record.cues);
        return cues;
    }

private:
    void configure(const Track& track) override { note("configure " + std::to_string(track.id)); }
    void enqueue(uint32_t trackId, const Sample& sample, uint32_t) override
    {
        note("enqueue " + std::to_string(trackId) + " " + std::to_string(sample.presentationTime));
    }
    void flush(uint32_t trackId) override { note("flush " + std::to_string(trackId)); }
    bool readyForMore(uint32_t) override { return m_record.pushReady; }
    void whenReadyForMore(uint32_t trackId, std::function<void()>) override { note("when ready " + std::to_string(trackId)); }
    void endOfTrack(uint32_t trackId) override { note("end " + std::to_string(trackId)); }
    void seekTo(double seconds) override { note("seek to " + number(seconds)); }
    void setDuration(double seconds) override { note("duration " + number(seconds)); }

    static std::string number(double value)
    {
        char text[32];
        snprintf(text, sizeof(text), "%g", value);
        return text;
    }

    void note(const std::string& call) { m_record.calls.push_back(m_name + " " + call); }

    void started(double startTime, const Probe& probe)
    {
        if (m_record.holdLoads) {
            m_holding = true;
            m_heldStart = startTime;
            m_heldProbe = probe;
            m_status.state = State::Loading;
            return;
        }
        if (m_record.failStatus >= 0) {
            m_status.state = State::Error;
            m_status.error.status = m_record.failStatus;
            m_status.error.message = "failed";
            return;
        }
        m_status.state = State::Ready;
        m_status.currentTime = startTime;
        m_status.qualities = m_record.qualities;
        m_status.quality = m_record.qualities.empty() ? -1 : 0;
        double duration = probe.hls ? 0 : m_record.fileDuration;
        for (auto& segment : probe.playlist.segments)
            duration += segment.duration;
        m_status.duration = probe.live ? INFINITY : duration;
        m_status.videoWidth = m_record.video ? m_record.width : 0;
        m_status.videoHeight = m_record.video ? m_record.height : 0;
    }

    std::string m_name;
    Record& m_record;
    Status m_status;
    double m_rate { 1 };
    unsigned m_seeksAsked { 0 };
    unsigned m_seeksLanded { 0 };
    bool m_holding { false };
    double m_heldStart { 0 };
    Probe m_heldProbe;
};

} // namespace Media
