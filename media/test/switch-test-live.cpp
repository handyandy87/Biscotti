// switch-test's StreamPlayer.

#include "StreamPlayer.h"

#include <functional>
#include <memory>
#include <string>

namespace SwitchTest {

std::unique_ptr<Biscotti::Player> makeLivePlayer(Media::Fetcher& fetcher, std::function<void(const std::string&)> log,
    Present::VideoSource*& screen)
{
    Media::StreamPlayer::Options options;
    options.log = std::move(log);
    options.fetcher = &fetcher;
    auto player = std::make_unique<Media::StreamPlayer>(options);
    screen = player.get();
    return player;
}

} // namespace SwitchTest
