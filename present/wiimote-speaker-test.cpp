// WiimoteSpeaker on the Mac against a fake AX remote ring, fake padscore and a fake clock: turning a
// speaker on and the callbacks that never come, packet cadence while a sound runs and the tail after
// it, a starved ring, a late pump that finds a backlog, WPADCanSendStreamData holding packets back, a
// remote that vanishes mid-sound, HOME, the system volume, the app's mute, gain and media mute, the
// connect greeting, the pcm source's clock and the resampler, a negative count from the ring, the
// line that holds packets while the remote is busy, refused sends that put WENC back, and the lead.
// make wiimote-speaker-test runs it.

#include "WiimoteSpeaker.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace Present;
using namespace WiimoteSpeakerTuning;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

constexpr int64_t kMs = 1000;
// AX's frame and what it makes for the remotes at 6 kHz in one.
constexpr int64_t kFrame = 3 * kMs;
constexpr uint32_t kFrameSamples = kRate * kFrame / 1000000;

class FakeSpeakers : public WiimoteSpeakerHardware {
public:
    int64_t clock { 0 };
    // AX's ring: samples made and not yet advanced past, and what each channel's samples read.
    uint32_t left { 0 };
    // A count samplesLeft answers once instead of the ring's, and what advancing by it does.
    int32_t oddLeft { 0 };
    // AXIsInit, and how many times it was asked.
    bool axIsUp { true };
    int axAsked { 0 };
    int leftReads { 0 };
    int16_t level[kChannels] { };
    bool canSendNow[kChannels] { true, true, true, true };
    int sendResult { 0 };
    int systemVolume { 80 };
    // Whether WPADControlSpeaker answers through the callback by itself, and with what.
    bool answers { true };
    int answer { 0 };
    WiimoteSpeaker* speaker { nullptr };
    std::vector<std::pair<int, int>> controls;
    std::vector<std::pair<int, int64_t>> sends;
    std::vector<std::vector<int16_t>> sent[kChannels];
    std::vector<bool> continuing[kChannels];
    int undos[kChannels] { };
    std::vector<std::string> lines;

    int32_t samplesLeft() override
    {
        ++leftReads;
        return oddLeft ? oddLeft : static_cast<int32_t>(left);
    }
    bool axUp() override
    {
        ++axAsked;
        return axIsUp;
    }
    uint32_t samples(int channel, int16_t* out, uint32_t count) override
    {
        count = std::min(count, left);
        for (uint32_t i = 0; i < count; ++i)
            out[i] = level[channel];
        return count;
    }
    uint32_t advance(uint32_t count) override
    {
        if (oddLeft) {
            uint32_t was = static_cast<uint32_t>(oddLeft);
            oddLeft = 0;
            left = 0;
            return was;
        }
        count = std::min(count, left);
        left -= count;
        return count;
    }
    void encode(int channel, bool more, const int16_t* samples, uint32_t count, uint8_t* out) override
    {
        sent[channel].emplace_back(samples, samples + count);
        continuing[channel].push_back(more);
        memset(out, 0, (count + 1) / 2);
    }
    void undo(int channel) override
    {
        ++undos[channel];
        sent[channel].pop_back();
        continuing[channel].pop_back();
    }
    bool canSend(int channel) override { return canSendNow[channel]; }
    int send(int channel, const uint8_t*, uint32_t size) override
    {
        CHECK(size == kPacketBytes);
        if (sendResult)
            return sendResult;
        sends.emplace_back(channel, clock);
        return 0;
    }
    int control(int channel, int command) override
    {
        controls.emplace_back(channel, command);
        if (answers && command != kOff && speaker)
            speaker->done(channel, answer);
        return 0;
    }
    int volume() override { return systemVolume; }
    int64_t now() override { return clock; }
    void log(const char* line) override { lines.push_back(line); }

    int count(int channel, int command) const
    {
        int n = 0;
        for (auto& c : controls)
            n += c.first == channel && c.second == command;
        return n;
    }
    int sendsOn(int channel) const
    {
        int n = 0;
        for (auto& s : sends)
            n += s.first == channel;
        return n;
    }
    bool logged(const char* part) const
    {
        for (auto& line : lines) {
            if (line.find(part) != std::string::npos)
                return true;
        }
        return false;
    }
};

// The default config has the speakers off, so a rig that plays starts from WIIMOTE_SPEAKER=1.
static WiimoteSpeakerConfig speakersOn()
{
    WiimoteSpeakerConfig config;
    config.set("WIIMOTE_SPEAKER", "1");
    return config;
}

struct Rig {
    FakeSpeakers hw;
    WiimoteSpeakerConfig config;
    WiimoteSpeaker speaker;
    int64_t madeUpTo { 0 };

    explicit Rig(WiimoteSpeakerConfig c = speakersOn())
        : config(c)
        , speaker(hw, config)
    {
        hw.speaker = &speaker;
    }

    // Runs AX's frames and the pump's steps up to clock + duration: AX adds kFrameSamples each frame,
    // the pump steps when its last step said, or every pumpEvery when that isn't 0.
    void run(int64_t duration, uint8_t present, int64_t pumpEvery = 0)
    {
        int64_t end = hw.clock + duration;
        int64_t nextStep = hw.clock;
        while (hw.clock < end) {
            while (madeUpTo + kFrame <= hw.clock) {
                madeUpTo += kFrame;
                hw.left += kFrameSamples;
            }
            if (hw.clock >= nextStep) {
                int64_t after = speaker.step(present);
                nextStep += pumpEvery ? pumpEvery : after;
            }
            hw.clock += kMs;
        }
    }
};

static void turningOn()
{
    Rig rig;
    rig.run(10 * kMs, 0x1);
    CHECK(rig.hw.controls.empty());
    CHECK(rig.speaker.ready() == 0);

    rig.speaker.want(true);
    rig.run(10 * kMs, 0x1);
    CHECK(rig.hw.count(0, kOn) == 1);
    CHECK(rig.hw.count(0, kPlay) == 1);
    CHECK(rig.speaker.state(0) == WiimoteSpeaker::State::Ready);
    CHECK(rig.speaker.ready() == 0x1);
    CHECK(rig.hw.count(1, kOn) == 0);
    CHECK(rig.hw.logged("system speaker volume 80"));

    // Nothing to send without a sound.
    CHECK(rig.hw.sends.empty());

    // The app stops wanting them.
    rig.speaker.want(false);
    rig.run(5 * kMs, 0x1);
    CHECK(rig.hw.count(0, kOff) == 1);
    CHECK(rig.speaker.ready() == 0);
}

static void noAnswer()
{
    Rig rig;
    rig.hw.answers = false;
    rig.speaker.want(true);
    rig.run(kControlWait + 10 * kMs, 0x1);
    CHECK(rig.speaker.state(0) == WiimoteSpeaker::State::Failed);
    CHECK(rig.speaker.counts(0).failures == 1);
    CHECK(rig.hw.count(0, kOff) >= 1);
    // Retries after kRetryAfter, at most kMostTries in all.
    rig.run(kMostTries * (kRetryAfter + kControlWait) + kRetryAfter, 0x1);
    CHECK(rig.hw.count(0, kOn) == kMostTries);
    CHECK(rig.speaker.counts(0).failures == kMostTries);

    // An error in the callback fails too.
    Rig refused;
    refused.hw.answer = -2;
    refused.speaker.want(true);
    refused.run(10 * kMs, 0x2);
    CHECK(refused.speaker.state(1) == WiimoteSpeaker::State::Failed);
    CHECK(refused.hw.logged("ON answered -2"));
}

static void cadence()
{
    Rig rig;
    rig.speaker.want(true);
    rig.run(20 * kMs, 0x1);
    rig.hw.level[0] = 1234;
    rig.hw.sends.clear();
    int64_t start = rig.hw.clock;
    rig.speaker.playing(0x1, 1000 * kMs);
    rig.run(1000 * kMs, 0x1);
    // 6 kHz in packets of 40 is 150 a second, give or take the edges.
    int sent = rig.hw.sendsOn(0);
    CHECK(sent >= 148 && sent <= 152);
    // No two packets further apart than the AX frames one takes and a pump step.
    int64_t widest = 0;
    for (size_t i = 1; i < rig.hw.sends.size(); ++i)
        widest = std::max(widest, rig.hw.sends[i].second - rig.hw.sends[i - 1].second);
    CHECK(widest <= 3 * kFrame + kSendStepEvery);
    CHECK(rig.hw.sends.front().second - start <= 2 * kStepEvery);
    // Each sound ends with a line about its packets.
    CHECK(!rig.hw.logged("channel 0 sound:"));
    // The first packet starts the encoder at rest, the rest continue it, and they carry AX's samples.
    CHECK(!rig.hw.continuing[0].front());
    CHECK(rig.hw.continuing[0].back());
    CHECK(rig.hw.sent[0].back()[0] == 1234);

    // The tail: kTailPackets more after the sound, then nothing.
    rig.hw.sends.clear();
    rig.run(200 * kMs, 0x1);
    CHECK(rig.hw.sendsOn(0) <= kTailPackets + 1);
    CHECK(!rig.speaker.sending(0));
    // The ring was drained all along, so nothing old waits.
    CHECK(rig.hw.left < kPacketSamples + kFrameSamples);
    CHECK(rig.speaker.droppedSamples() == 0);
    CHECK(rig.hw.logged("channel 0 sound:"));
    CHECK(rig.hw.logged("lost to a full line, busy 0, refused 0"));
    // Idle again, the pump goes back to its slow step.
    CHECK(rig.speaker.step(0x1) == kStepEvery);
    rig.speaker.playing(0x1, 100 * kMs);
    CHECK(rig.speaker.step(0x1) == kSendStepEvery);
}

static void starveAndBacklog()
{
    Rig rig;
    rig.speaker.want(true);
    rig.run(20 * kMs, 0x1);
    rig.speaker.playing(0x1, 500 * kMs);
    // AX stops making samples: no packets, no padding of its own, nothing breaks.
    rig.madeUpTo = rig.hw.clock + 100 * kMs;
    rig.hw.sends.clear();
    rig.run(100 * kMs, 0x1);
    CHECK(rig.hw.sends.empty());
    // It comes back and packets follow again.
    rig.run(100 * kMs, 0x1);
    CHECK(rig.hw.sendsOn(0) >= 13);

    // A pump 50 ms late finds a backlog: the oldest go, at most kMostBacklog stay.
    rig.hw.sends.clear();
    uint32_t before = rig.speaker.droppedSamples();
    rig.run(200 * kMs, 0x1, 50 * kMs);
    CHECK(rig.speaker.droppedSamples() > before);
    // Each late step sends at most kMostBacklog / kPacketSamples packets.
    int perStep = static_cast<int>(kMostBacklog / kPacketSamples);
    CHECK(rig.hw.sendsOn(0) <= 4 * perStep + perStep);
}

static void busy()
{
    Rig rig;
    rig.speaker.want(true);
    rig.run(20 * kMs, 0x1);
    rig.speaker.playing(0x1, 300 * kMs);
    // A remote busy for 15 ms: the packets wait in line and all go after, none lost.
    rig.run(20 * kMs, 0x1);
    rig.hw.canSendNow[0] = false;
    int before = rig.hw.sendsOn(0);
    rig.run(15 * kMs, 0x1);
    CHECK(rig.hw.sendsOn(0) == before);
    CHECK(rig.speaker.counts(0).busy >= 10);
    rig.hw.canSendNow[0] = true;
    rig.run(65 * kMs, 0x1);
    // 100 ms of the sound so far is 15 packets, give or take the edges.
    CHECK(rig.hw.sendsOn(0) >= 14 && rig.hw.sendsOn(0) <= 16);
    CHECK(rig.speaker.counts(0).lost == 0);

    // Busy for 100 ms: the line keeps the newest kQueuePackets, the rest are lost.
    rig.hw.canSendNow[0] = false;
    rig.hw.sends.clear();
    rig.run(100 * kMs, 0x1);
    CHECK(rig.hw.sends.empty());
    CHECK(rig.speaker.counts(0).lost >= 10);
    rig.hw.canSendNow[0] = true;
    rig.run(10 * kMs, 0x1);
    CHECK(rig.hw.sendsOn(0) >= static_cast<int>(kQueuePackets));

    // A refused send puts WENC back and the same packet goes again, so the encoder never runs ahead.
    rig.hw.level[0] = 777;
    rig.run(20 * kMs, 0x1);
    size_t encoded = rig.hw.sent[0].size();
    rig.hw.sendResult = -2;
    rig.run(20 * kMs, 0x1);
    CHECK(rig.speaker.counts(0).refused >= 2);
    CHECK(rig.hw.undos[0] == static_cast<int>(rig.speaker.counts(0).refused));
    CHECK(rig.hw.sent[0].size() == encoded);
    rig.hw.sendResult = 0;
    rig.run(20 * kMs, 0x1);
    CHECK(rig.hw.sent[0].size() > encoded);
    CHECK(rig.hw.continuing[0].back());
}

static void oddCount()
{
    // The ring answers -176 at the first step: advanced by it once, logged, and not counted as dropped.
    Rig rig;
    rig.hw.oddLeft = -176;
    rig.speaker.want(true);
    rig.run(20 * kMs, 0x1);
    CHECK(rig.speaker.droppedSamples() == 0);
    CHECK(rig.hw.logged("AXRmtGetSamplesLeft answered -176, AXRmtAdvancePtr by it answered -176, now 0"));
    // Then it runs as usual.
    rig.speaker.playing(0x1, 200 * kMs);
    rig.run(200 * kMs, 0x1);
    CHECK(rig.hw.sendsOn(0) >= 28);
    CHECK(rig.speaker.droppedSamples() == 0);
}

static void axNotUp()
{
    // Before AX is up the pump reads no ring, says so once, and counts the passes it waited.
    Rig rig;
    rig.hw.axIsUp = false;
    rig.hw.oddLeft = -36;
    rig.speaker.want(true);
    rig.run(60 * kMs, 0x1);
    CHECK(rig.hw.axAsked > 3 && rig.hw.leftReads == 0);
    CHECK(rig.hw.sends.empty());
    CHECK(rig.hw.logged("AX isn't initialized, the pump waits for it"));
    // Up: the first read is the ring's, and the pump runs as usual.
    rig.hw.axIsUp = true;
    rig.hw.oddLeft = 0;
    rig.run(20 * kMs, 0x1);
    CHECK(rig.hw.leftReads > 0);
    CHECK(rig.hw.logged("AX is up after"));
    rig.speaker.playing(0x1, 200 * kMs);
    rig.run(200 * kMs, 0x1);
    CHECK(rig.hw.sendsOn(0) >= 28);
}

static void lead()
{
    WiimoteSpeakerConfig config = speakersOn();
    CHECK(config.set("WIIMOTE_SPEAKER_LEAD", "2"));
    CHECK(config.lead == 2);
    CHECK(!config.set("WIIMOTE_SPEAKER_LEAD", "0"));
    CHECK(!config.set("WIIMOTE_SPEAKER_LEAD", "5"));
    CHECK(!config.set("WIIMOTE_SPEAKER_LEAD", "22"));
    Rig rig(config);
    rig.speaker.want(true);
    rig.run(20 * kMs, 0x1);
    rig.hw.sends.clear();
    int64_t start = rig.hw.clock;
    rig.speaker.playing(0x1, 200 * kMs);
    rig.run(200 * kMs, 0x1);
    // The first packet waits for a second one, then two go close together and the rate is the plain one.
    CHECK(rig.hw.sends.size() >= 2);
    CHECK(rig.hw.sends[0].second - start >= kPacketEvery);
    CHECK(rig.hw.sends[1].second - rig.hw.sends[0].second <= kSendStepEvery);
    CHECK(rig.hw.sendsOn(0) >= 28 && rig.hw.sendsOn(0) <= 32);

    // A sound shorter than the lead still goes once it ends.
    WiimoteSpeakerConfig four = speakersOn();
    CHECK(four.set("WIIMOTE_SPEAKER_LEAD", "4"));
    WiimoteSpeakerConfig pcm = four;
    CHECK(pcm.set("WIIMOTE_SPEAKER_SOURCE", "pcm"));
    Rig shortSound(pcm);
    shortSound.speaker.want(true);
    shortSound.run(20 * kMs, 0x1);
    std::vector<int16_t> clip(kPacketSamples, 1000);
    shortSound.speaker.clip(0x1, clip.data(), static_cast<uint32_t>(clip.size()));
    shortSound.run(100 * kMs, 0x1);
    CHECK(shortSound.hw.sendsOn(0) == 1 + kTailPackets);
}

static void vanishing()
{
    Rig rig;
    rig.speaker.want(true);
    rig.run(20 * kMs, 0x3);
    CHECK(rig.speaker.ready() == 0x3);
    rig.speaker.playing(0x3, 500 * kMs);
    rig.run(50 * kMs, 0x3);
    CHECK(rig.speaker.sending(1));
    // Channel 1 goes mid-sound: its speaker goes off, nothing more goes to it, channel 0 goes on.
    rig.hw.sends.clear();
    rig.run(50 * kMs, 0x1);
    CHECK(rig.hw.count(1, kOff) == 1);
    CHECK(rig.hw.sendsOn(1) == 0);
    CHECK(rig.hw.sendsOn(0) >= 6);
    CHECK(rig.speaker.ready() == 0x1);
    CHECK(rig.hw.logged("channel 1 off (remote gone)"));
    // It comes back: on again, and the old sound doesn't carry over.
    rig.run(20 * kMs, 0x3);
    CHECK(rig.hw.count(1, kOn) == 2);
    CHECK(!rig.speaker.sending(1));
}

static void home()
{
    Rig rig;
    rig.speaker.want(true);
    rig.run(20 * kMs, 0xf);
    rig.speaker.playing(0xf, 500 * kMs);
    rig.run(20 * kMs, 0xf);
    rig.speaker.release();
    for (int channel = 0; channel < kChannels; ++channel) {
        CHECK(rig.hw.count(channel, kOff) == 1);
        CHECK(rig.speaker.state(channel) == WiimoteSpeaker::State::Off);
    }
    CHECK(rig.speaker.ready() == 0);
    // Nothing turns on or sends while HOME has the foreground.
    rig.hw.sends.clear();
    rig.hw.controls.clear();
    rig.hw.systemVolume = 20;
    rig.run(100 * kMs, 0xf);
    CHECK(rig.hw.sends.empty());
    CHECK(rig.hw.controls.empty());
    // Back: on again with the volume HOME may have changed, and the old sound is gone.
    rig.speaker.acquire();
    rig.run(20 * kMs, 0xf);
    CHECK(rig.hw.count(0, kOn) == 1);
    CHECK(rig.hw.logged("system speaker volume 20"));
    CHECK(!rig.speaker.sending(0));
    // No connect greeting for remotes that were there before HOME.
    CHECK(rig.speaker.takeConnected() == 0);

    // stop() turns every speaker off and nothing comes on after.
    rig.speaker.stop();
    CHECK(rig.hw.count(3, kOff) == 1);
    rig.hw.controls.clear();
    rig.run(20 * kMs, 0xf);
    CHECK(rig.hw.controls.empty());
}

static void systemVolume()
{
    Rig rig;
    rig.hw.systemVolume = 0;
    rig.speaker.want(true);
    rig.run(20 * kMs, 0x1);
    CHECK(rig.hw.controls.empty());
    CHECK(rig.hw.logged("so the speakers stay off"));
    // The setting is read again after HOME, never set.
    rig.hw.systemVolume = 64;
    rig.speaker.release();
    rig.speaker.acquire();
    rig.run(20 * kMs, 0x1);
    CHECK(rig.speaker.ready() == 0x1);
}

static void mutes()
{
    Rig rig;
    rig.speaker.want(true);
    rig.run(20 * kMs, 0x1);
    rig.speaker.playing(0x1, 500 * kMs);
    rig.run(20 * kMs, 0x1);
    CHECK(rig.speaker.sending(0));
    rig.speaker.setMuted(true);
    CHECK(rig.speaker.quiet());
    CHECK(!rig.speaker.sending(0));
    // Ready stays, so the app's sounds know a speaker is there and stay off the TV.
    CHECK(rig.speaker.ready() == 0x1);
    rig.hw.sends.clear();
    rig.speaker.playing(0x1, 100 * kMs);
    rig.run(50 * kMs, 0x1);
    CHECK(rig.hw.sends.empty());
    rig.speaker.setMuted(false);

    // Media mutes only when the app says so.
    rig.speaker.setMediaPlaying(true);
    CHECK(!rig.speaker.quiet());
    rig.speaker.setMuteForMedia(true);
    CHECK(rig.speaker.quiet());
    rig.speaker.setMediaPlaying(false);
    CHECK(!rig.speaker.quiet());
    rig.speaker.setMuteForMedia(false);

    // The media session start and stop mute and unmute by themselves.
    rig.speaker.mediaSession(true);
    CHECK(rig.speaker.quiet());
    rig.speaker.mediaSession(false);
    CHECK(!rig.speaker.quiet());

    rig.speaker.setGain(2);
    CHECK(rig.speaker.gain() == 1);
    rig.speaker.setGain(-1);
    CHECK(rig.speaker.gain() == 0);

    // Unset is the same as WIIMOTE_SPEAKER=0: nothing at all, and =1 is what turns it on.
    WiimoteSpeakerConfig off;
    CHECK(!off.enabled);
    CHECK(off.set("WIIMOTE_SPEAKER", "0"));
    CHECK(!off.enabled);
    CHECK(speakersOn().enabled);
    Rig quiet(off);
    quiet.speaker.want(true);
    quiet.run(20 * kMs, 0x1);
    CHECK(quiet.hw.controls.empty());
    CHECK(quiet.speaker.ready() == 0);
    CHECK(!quiet.speaker.connectSound());
}

static void greeting()
{
    WiimoteSpeakerConfig config = speakersOn();
    CHECK(config.set("WIIMOTE_SPEAKER_CONNECT", "1"));
    Rig rig(config);
    CHECK(rig.speaker.connectSound());
    rig.speaker.want(true);
    // Channel 0 was there at start.
    rig.run(20 * kMs, 0x1);
    CHECK(rig.speaker.takeConnected() == 0);
    // Channel 2 connects: greeted once, after its speaker is on.
    rig.run(20 * kMs, 0x5);
    CHECK(rig.speaker.takeConnected() == 0x4);
    CHECK(rig.speaker.takeConnected() == 0);
    // It leaves and comes back: greeted again.
    rig.run(20 * kMs, 0x1);
    rig.run(20 * kMs, 0x5);
    CHECK(rig.speaker.takeConnected() == 0x4);
}

static void pcmSource()
{
    WiimoteSpeakerConfig config = speakersOn();
    CHECK(config.set("WIIMOTE_SPEAKER_SOURCE", "pcm"));
    CHECK(!config.set("WIIMOTE_SPEAKER_SOURCE", "mp3"));
    CHECK(!config.set("WIIMOTE_SPEAKER", "yes"));
    CHECK(!config.set("WIIMOTE_OTHER", "1"));
    Rig rig(config);
    CHECK(rig.speaker.wantsClips());
    rig.speaker.want(true);
    rig.run(20 * kMs, 0x1);
    // 100 ms of sound at kRate: 15 packets, then the tail.
    std::vector<int16_t> clip(kRate / 10, 1000);
    rig.speaker.setGain(0.5f);
    rig.hw.sends.clear();
    rig.speaker.clip(0x1, clip.data(), static_cast<uint32_t>(clip.size()));
    rig.run(300 * kMs, 0x1);
    CHECK(rig.hw.sendsOn(0) == 15 + kTailPackets);
    CHECK(rig.hw.sent[0][rig.hw.sent[0].size() - kTailPackets - 1][0] == 500);
    CHECK(rig.hw.sent[0].back()[0] == 0);
    // A late step catches up at most kMostLate packets.
    rig.hw.sends.clear();
    rig.speaker.clip(0x1, clip.data(), static_cast<uint32_t>(clip.size()));
    rig.run(300 * kMs, 0x1, 100 * kMs);
    CHECK(rig.hw.sendsOn(0) <= 3 * (kMostLate + 1) + static_cast<int>(kQueuePackets));
    // The AX ring is left alone.
    CHECK(rig.hw.left > 0);
}

static void resampler()
{
    // 48 kHz to 6 kHz is the mean of each 8, so a 12 kHz tone goes and a level stays.
    std::vector<int16_t> tone(4800);
    for (size_t i = 0; i < tone.size(); ++i)
        tone[i] = (i / 2) % 2 ? 8000 : -8000;
    auto out = remoteSamples(tone.data(), static_cast<uint32_t>(tone.size()), 48000);
    CHECK(out.size() == 600);
    int peak = 0;
    for (int16_t s : out)
        peak = std::max(peak, std::abs(static_cast<int>(s)));
    CHECK(peak == 0);
    std::vector<int16_t> flat(441, 3000);
    out = remoteSamples(flat.data(), static_cast<uint32_t>(flat.size()), 44100);
    CHECK(out.size() == 60);
    CHECK(out.front() == 3000 && out.back() == 3000);
    CHECK(remoteSamples(nullptr, 10, 48000).empty());
}

int main()
{
    turningOn();
    noAnswer();
    cadence();
    starveAndBacklog();
    busy();
    oddCount();
    axNotUp();
    lead();
    vanishing();
    home();
    systemVolume();
    mutes();
    greeting();
    pcmSource();
    resampler();
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("wiimote speaker: all passed\n");
    return 0;
}
