// Publishes a player's audio and pictures to Biscotti::playerHealth from its audio loop, for the
// engine's paint workers. Several players can play at once, a video and audio elements, so each
// publisher keeps its own numbers in a slot and every publish sums the playing slots up: playing
// while any plays, the audio of the one nearest its low mark, the pictures of the video with the
// fewest ready, and software video while any has it. A player that isn't playing and hasn't
// published writes nothing, so an idle one leaves the others' numbers alone.

#pragma once

#include "BiscottiPlayerHealth.h"

#include <atomic>
#include <cstdint>

// One publisher's numbers.
struct HealthSlot {
    std::atomic<bool> used { false };
    std::atomic<uint32_t> playing { 0 };
    std::atomic<uint32_t> hasAudio { 0 };
    std::atomic<uint32_t> hasVideo { 0 };
    std::atomic<uint32_t> audioQueued { 0 };
    std::atomic<uint32_t> audioLow { 0 };
    std::atomic<uint32_t> picturesReady { 0 };
    std::atomic<uint32_t> softwareVideo { 0 };
};

class HealthPublisher {
public:
    // Publishers past this many publish nothing.
    static constexpr unsigned kSlots = 16;

    HealthPublisher()
    {
        for (unsigned index = 0; index < kSlots; ++index) {
            bool expected = false;
            if (s_slots[index].used.compare_exchange_strong(expected, true)) {
                m_slot = &s_slots[index];
                break;
            }
        }
    }

    // A player that goes away mid-play stops the audio loop before it can publish that it stopped.
    ~HealthPublisher()
    {
        if (!m_slot)
            return;
        bool published = m_published;
        store(m_slot->playing, 0);
        m_slot->used.store(false, std::memory_order_release);
        if (published)
            sum();
    }

    HealthPublisher(const HealthPublisher&) = delete;
    HealthPublisher& operator=(const HealthPublisher&) = delete;

    // underruns and drops are the player's own counts, which may start over. softwareVideo while a
    // software decoder has the video.
    void publish(bool playing, bool hasAudio, bool hasVideo, uint32_t audioQueued, uint32_t audioLow, uint32_t picturesReady,
        uint32_t underruns, uint32_t drops, bool softwareVideo = false)
    {
        uint32_t newUnderruns = underruns >= m_underruns ? underruns - m_underruns : underruns;
        uint32_t newDrops = drops >= m_drops ? drops - m_drops : drops;
        m_underruns = underruns;
        m_drops = drops;
        if (!m_slot || (!playing && !m_published))
            return;
        m_published = playing;
        auto& health = Biscotti::playerHealth;
        store(m_slot->hasAudio, hasAudio);
        store(m_slot->hasVideo, hasVideo);
        store(m_slot->audioQueued, audioQueued);
        store(m_slot->audioLow, audioLow);
        store(m_slot->picturesReady, picturesReady);
        store(m_slot->softwareVideo, softwareVideo);
        store(m_slot->playing, playing);
        if (newUnderruns)
            health.underruns.fetch_add(newUnderruns, std::memory_order_relaxed);
        if (newDrops)
            health.drops.fetch_add(newDrops, std::memory_order_relaxed);
        sum();
    }

private:
    static void store(std::atomic<uint32_t>& field, uint32_t value) { field.store(value, std::memory_order_relaxed); }
    static uint32_t load(const std::atomic<uint32_t>& field) { return field.load(std::memory_order_relaxed); }

    // Two publishers summing at once can leave one's older sum for a moment; the next publish puts
    // it right.
    static void sum()
    {
        bool playing = false;
        bool software = false;
        const HealthSlot* audio = nullptr;
        const HealthSlot* video = nullptr;
        int64_t audioMargin = 0;
        for (auto& slot : s_slots) {
            if (!slot.used.load(std::memory_order_acquire) || !load(slot.playing))
                continue;
            playing = true;
            software = software || load(slot.softwareVideo);
            int64_t margin = static_cast<int64_t>(load(slot.audioQueued)) - load(slot.audioLow);
            if (load(slot.hasAudio) && (!audio || margin < audioMargin)) {
                audio = &slot;
                audioMargin = margin;
            }
            if (load(slot.hasVideo) && (!video || load(slot.picturesReady) < load(video->picturesReady)))
                video = &slot;
        }
        auto& health = Biscotti::playerHealth;
        store(health.hasAudio, audio != nullptr);
        store(health.audioQueued, audio ? load(audio->audioQueued) : 0);
        store(health.audioLow, audio ? load(audio->audioLow) : 0);
        store(health.hasVideo, video != nullptr);
        store(health.picturesReady, video ? load(video->picturesReady) : 0);
        store(health.softwareVideo, software);
        store(health.playing, playing);
    }

    inline static HealthSlot s_slots[kSlots];

    HealthSlot* m_slot { nullptr };
    uint32_t m_underruns { 0 };
    uint32_t m_drops { 0 };
    bool m_published { false };
};
