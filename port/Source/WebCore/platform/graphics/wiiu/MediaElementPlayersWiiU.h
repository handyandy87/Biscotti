// Where the Wii U's media engine gets each element's player: the app's factory, which the app sets
// through Biscotti::setElementPlayers before the first page loads. video says the element is a
// <video>. Without one, nothing plays, and clearing it drops every player it made.

#pragma once

#include <functional>
#include <memory>

namespace Media {
class ElementPlayer;
}

namespace WebCore {

using MediaElementPlayerFactory = std::function<std::unique_ptr<Media::ElementPlayer>(bool video)>;

WEBCORE_EXPORT void setMediaElementPlayers(MediaElementPlayerFactory&&);

} // namespace WebCore
