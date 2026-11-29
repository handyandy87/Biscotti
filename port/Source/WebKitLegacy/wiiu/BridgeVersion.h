/*
 * The version of what a page gets as window.wiiu, which it reads as window.wiiu.version.
 *
 * major goes up when a member goes away, or takes, does or answers something different, so a page
 * written for the last one could break. minor goes up when something's added that a page can check
 * for: a member, an event, a state, a capability name. patch goes up for a fix to how something
 * already there behaves, with nothing a page reads changed in shape. The parts after the one that
 * goes up go back to 0.
 */

#pragma once

namespace Biscotti {

constexpr int kBridgeMajor = 1;
constexpr int kBridgeMinor = 27;
constexpr int kBridgePatch = 0;

} // namespace Biscotti
