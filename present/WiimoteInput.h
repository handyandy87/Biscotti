// Wii Remotes, Nunchuks, Classic Controllers and Pro Controllers on the console: KPAD and WPAD
// behind WiimoteReader, read on a thread of its own. An app that never makes one leaves KPAD
// alone.
//
// start() reads the WIIMOTE_* switches from env.txt (see WiimoteLogic.h), turns on Pro Controller
// support, starts KPAD with four channels and starts two threads from the thread table: the input
// thread (row WIIMOTE_INPUT) reads every few milliseconds, and the info thread (row WIIMOTE_INFO)
// makes the slow WPADGetInfo calls. While HOME has the foreground neither does anything, and the
// first read after it starts the held state over. VPADInit comes first, from the app, since the
// GamePad's sensor bar is a VPAD call.
//
// The remotes' motors run through WiimoteRumble's gate: a hover pulse when the pointer goes onto
// something the app's hit test (or hover()) says takes a click, a select pulse when it's clicked,
// and whatever the app asks for with rumble(). Every motor goes off at HOME, on a drop and at stop().
//
// The remotes' speakers run through WiimoteSpeaker on a third thread (row WIIMOTE_SPEAKER), which
// sends AX's remote samples to each remote that plays. AppSounds::setSpeakers(speakers()) gives an
// app's UI sounds to it. Every speaker goes off at HOME, on a drop and at stop().
// MotionPlus goes on for any remote that has one, and off at stop(). pointerState() is what each
// channel's hand cursor shows, which WiimoteCursorLayer draws.

#pragma once

#include "WiimoteReader.h"

#include <functional>
#include <vector>

struct KPADStatus;

namespace Present {

class RemoteSpeakers;
class WiimoteSpeaker;

class WiimoteInput {
public:
    WiimoteInput();
    // Stops the threads. KPAD stays initialized.
    ~WiimoteInput();

    // Every log line also goes to sink, from any thread, besides the system log. Before start.
    void setLogSink(std::function<void(const char*)> sink);

    // After env.txt is read. False with WIIMOTE=0 or when the threads wouldn't start.
    bool start();
    void stop();
    bool running() const { return m_impl != nullptr; }

    // As WiimoteReader, from any thread.
    void take(std::vector<WiimoteEvent>& events);
    WiimoteInfo info(int channel);
    WiimoteAnalog analog(int channel);
    uint32_t buttons(int channel);
    bool pointer(float& x, float& y);
    int pointerOwner();
    bool pointerMode();
    // channel's last pos before the calibration and how many microseconds ago it was seen, for the
    // calibration screen. False before any, or before start.
    bool rawPos(int channel, float& posX, float& posY, int64_t& age);
    // The pointer's calibration, from the next sample on. False when it's refused or before start.
    bool setCalibration(const WiimoteCalibration& calibration);
    WiimoteCalibration calibration();
    // As WiimoteReader, from any thread.
    WiimotePointerState pointerState(int channel);
    bool tiltOn(int channel);
    int motionPlusMode(int channel);
    void setBlocked(bool blocked);
    void setMap(WiimoteKind kind, const std::vector<WiimoteBinding>& rows);

    // For the on-screen keyboard, from any thread: channel's newest KPADStatus, with every trigger
    // and release since the last call. False with no remote connected on channel.
    bool keyboardStatus(int channel, KPADStatus& status);

    // As WiimoteReader, from any thread. channel -1 is the pointer's owner.
    bool rumble(int channel, WiimoteRumbleKind kind);
    bool rumble(int channel, WiimoteRumbleKind kind, const WiimotePulse& pulse);
    // Also mutes the speakers while it plays, when the app asked for that.
    void setMediaPlaying(bool playing);
    void hover(uint32_t target);
    uint32_t hoverTarget();
    // Before start. Runs on the input thread, see WiimoteReader::setHitTest.
    void setHitTest(std::function<uint32_t(float x, float y)> hitTest);

    // The speakers for AppSounds, nullptr before start. Gain 0 to 1 on the app's remote sounds, its
    // mute, and whether media mutes them. The speaker volume itself is the HOME Menu's setting.
    RemoteSpeakers* speakers();
    void setSpeakerGain(float gain);
    void setSpeakerMuted(bool muted);
    void setSpeakerMuteForMedia(bool on);
    // The pump itself, for a probe's counts. nullptr before start.
    WiimoteSpeaker* speaker();

    struct Impl;

private:
    Impl* m_impl { nullptr };
    std::function<void(const char*)> m_sink;
    std::function<uint32_t(float, float)> m_hitTest;
};

} // namespace Present
