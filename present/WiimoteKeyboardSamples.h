// The newest KPADStatus of each remote channel, kept for the on-screen keyboard. The reader's input
// thread feeds every batch it reads and the main thread takes one status a frame, so a press that
// came and went between two frames still arrives: take() sends the triggers and releases of every
// sample since the last take, on the status of the newest one. Status is KPADStatus on the console
// and a stand-in with the same member names in the Mac test.

#pragma once

#include "WiimoteMaps.h"

#include <cstdint>
#include <mutex>

namespace Present {

template <typename Status, int Channels = 4>
class WiimoteKeyboardSamples {
public:
    // Newest first, as KPADReadEx answers.
    void feed(int channel, const Status* samples, int count)
    {
        if (channel < 0 || channel >= Channels || count <= 0)
            return;
        std::lock_guard<std::mutex> locker(m_lock);
        Slot& slot = m_slots[channel];
        for (int i = count - 1; i >= 0; --i) {
            slot.trigger |= samples[i].trigger;
            slot.release |= samples[i].release;
            slot.extensionTrigger |= extensionTrigger(samples[i]);
            slot.extensionRelease |= extensionRelease(samples[i]);
        }
        slot.latest = samples[0];
        slot.have = true;
        ++slot.fed;
    }

    // False before the first feed, or after reset(). out.trigger and out.release carry what came in
    // since the last take, and the extension's own the same.
    bool take(int channel, Status& out)
    {
        if (channel < 0 || channel >= Channels)
            return false;
        std::lock_guard<std::mutex> locker(m_lock);
        Slot& slot = m_slots[channel];
        if (!slot.have)
            return false;
        out = slot.latest;
        out.trigger = slot.trigger;
        out.release = slot.release;
        setExtension(out, slot.extensionTrigger, slot.extensionRelease);
        slot.trigger = slot.release = slot.extensionTrigger = slot.extensionRelease = 0;
        return true;
    }

    // A channel that left, or a foreground that was lost: nothing to take until the next feed.
    void reset(int channel)
    {
        if (channel < 0 || channel >= Channels)
            return;
        std::lock_guard<std::mutex> locker(m_lock);
        m_slots[channel] = Slot();
    }

    // Batches fed to channel since start, for the log.
    uint32_t fed(int channel)
    {
        if (channel < 0 || channel >= Channels)
            return 0;
        std::lock_guard<std::mutex> locker(m_lock);
        return m_slots[channel].fed;
    }

private:
    struct Slot {
        Status latest {};
        bool have { false };
        uint32_t trigger { 0 };
        uint32_t release { 0 };
        uint32_t extensionTrigger { 0 };
        uint32_t extensionRelease { 0 };
        uint32_t fed { 0 };
    };

    static bool isNunchuk(uint8_t type) { return type == WiimoteExtension::Nunchuk || type == WiimoteExtension::MotionPlusNunchuk; }
    static bool isClassic(uint8_t type) { return type == WiimoteExtension::Classic || type == WiimoteExtension::MotionPlusClassic; }
    static bool isPro(uint8_t type) { return type == WiimoteExtension::Pro; }

    static uint32_t extensionTrigger(const Status& s)
    {
        uint8_t type = static_cast<uint8_t>(s.extensionType);
        return isNunchuk(type) ? s.nunchuk.trigger : isClassic(type) ? s.classic.trigger : isPro(type) ? s.pro.trigger : 0;
    }
    static uint32_t extensionRelease(const Status& s)
    {
        uint8_t type = static_cast<uint8_t>(s.extensionType);
        return isNunchuk(type) ? s.nunchuk.release : isClassic(type) ? s.classic.release : isPro(type) ? s.pro.release : 0;
    }
    static void setExtension(Status& s, uint32_t trigger, uint32_t release)
    {
        uint8_t type = static_cast<uint8_t>(s.extensionType);
        if (isNunchuk(type)) {
            s.nunchuk.trigger = trigger;
            s.nunchuk.release = release;
        } else if (isClassic(type)) {
            s.classic.trigger = trigger;
            s.classic.release = release;
        } else if (isPro(type)) {
            s.pro.trigger = trigger;
            s.pro.release = release;
        }
    }

    std::mutex m_lock;
    Slot m_slots[Channels];
};

} // namespace Present
