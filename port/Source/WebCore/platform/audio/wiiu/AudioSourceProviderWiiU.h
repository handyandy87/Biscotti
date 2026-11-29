// An element's audio for a MediaElementAudioSourceNode. When a node takes the element, the element's
// player gets an AudioTap, its backend tees the decoded audio into it and its own voices go quiet,
// and the render thread reads the tap here, as far ahead of what AX plays as the context's output
// runs. When the node goes, the player gets its voices back. The main thread tells the node the
// format once the backend has written some, and again when it changes, from the player's poll.
//
// env.txt: WEB_AUDIO_ELEMENT_SOURCE=0 leaves the element on its own voices and the node silent, the
// way a port without this is.

#pragma once

#if ENABLE(WEB_AUDIO) && ENABLE(VIDEO)

#include "AudioSourceProvider.h"
#include "AudioSourceProviderClient.h"
#include <atomic>
#include <memory>
#include <wtf/Function.h>
#include <wtf/TZoneMalloc.h>

namespace Media {
class AudioTap;
}

namespace WebCore {

class AudioSourceProviderWiiU final : public AudioSourceProvider {
    WTF_MAKE_TZONE_ALLOCATED(AudioSourceProviderWiiU);

public:
    using TapChanged = Function<void(std::shared_ptr<Media::AudioTap>)>;

    // nullptr when WEB_AUDIO_ELEMENT_SOURCE is 0. tapChanged gets the tap when a node takes the
    // element and nullptr when it gives it back, on the main thread.
    static std::unique_ptr<AudioSourceProviderWiiU> create(TapChanged&&);
    explicit AudioSourceProviderWiiU(TapChanged&&);
    ~AudioSourceProviderWiiU();

    // On the render thread.
    void provideInput(AudioBus&, size_t framesToProcess) final;

    // On the main thread.
    void setClient(WeakPtr<AudioSourceProviderClient>&&) final;
    // The tap while a node has the element, for a player made after it took it.
    std::shared_ptr<Media::AudioTap> taken() const;
    // Tells the node about a format it hasn't heard yet.
    void update();

private:
    void giveBack();

    TapChanged m_tapChanged;
    WeakPtr<AudioSourceProviderClient> m_client;
    // A node has the element's audio.
    bool m_taken { false };
    // Made when the first node takes the element and kept until this goes, so the render thread
    // never sees it change.
    std::shared_ptr<Media::AudioTap> m_tap;
    std::atomic<Media::AudioTap*> m_reading { nullptr };
    uint32_t m_toldRate { 0 };
    uint32_t m_toldChannels { 0 };
    double m_lead { 0 };
};

} // namespace WebCore

#endif // ENABLE(WEB_AUDIO) && ENABLE(VIDEO)
