/*
 * window.wiiu: what a page from one of the app's own origins gets from the engine.
 */

#pragma once

#include "BridgeCapabilities.h"
#include "Community.h"
#include "Wake.h"
#include "VideoMode.h"
#include <JavaScriptCore/JSBase.h>
#include <functional>
#include <string>
#include <vector>

namespace Biscotti {

// The native functions the installers below made for one page. A page can keep a function past
// what it calls, so whoever owns that has the functions revoked before it changes or goes:
// revoke() clears each one's private data, and a function with none answers as if the service
// were missing. Holds every function it keeps alive until revoke().
class BridgeCalls {
public:
    BridgeCalls() = default;
    BridgeCalls(const BridgeCalls&) = delete;
    BridgeCalls& operator=(const BridgeCalls&) = delete;
    ~BridgeCalls() { revoke(); }

    // A function from another page's context revokes this page's first.
    void keep(JSGlobalContextRef, JSObjectRef function);
    void revoke();
    size_t size() const { return m_functions.size(); }

private:
    JSGlobalContextRef m_context { nullptr };
    std::vector<JSObjectRef> m_functions;
};

// Each installer below that takes a BridgeCalls* hands it every native function it makes, when it
// isn't null. Then what a comment says has to outlive the page only has to last until its revoke().

// Puts window.wiiu on the page whose window context has, with player, discovery and connect when
// they aren't null, and version, capabilities and has() when capabilities isn't. Returns an empty
// string, or what went wrong, in which case the page still has window.wiiu, its player, its
// discovery and its connect.
std::string installBridge(JSGlobalContextRef, JSObjectRef player, JSObjectRef discovery, JSObjectRef connect, const Capabilities*, JSObjectRef gamePad = nullptr);

// Gives the window.wiiu installBridge put on this page foreground and its event, and exit() when
// exitHandler isn't null: the page calls *exitHandler, which has to outlive the page. Returns an empty string, or
// what went wrong.
std::string installLifecycle(JSGlobalContextRef, std::function<void()>* exitHandler, BridgeCalls* = nullptr);

// Gives the window.wiiu installBridge put on this page app: exit() calls *exitHandler when that
// isn't null, and address reads (*address)() each time when that isn't null, "" otherwise. Both
// have to outlive the page. Returns an empty string, or what went wrong.
std::string installApp(JSGlobalContextRef, std::function<void()>* exitHandler, std::function<std::string()>* address, BridgeCalls* = nullptr);

// Gives the window.wiiu installBridge put on this page chat: start() answers (*start)(), and
// update() hands *update the JSON ChatBridge.h's script made, or "null", and messages() hands
// *messages its JSON array, and emotes() hands *emotes its JSON object. All of them have to outlive
// the page, and *messages, *emotes and *notice may be empty.
// Returns an empty string, or what went wrong.
std::string installChat(JSGlobalContextRef, std::function<bool()>* start, std::function<void(const std::string&)>* update,
    std::function<void(const std::string&)>* messages, std::function<void(const std::string&)>* emotes,
    std::function<void(const std::string&)>* notice, BridgeCalls* = nullptr);

// Gives the window.wiiu installBridge put on this page wake: network() reads the console network of
// *slot, read at each call, and send() calls its send, which has the last word on every datagram. A
// View that drops its service leaves the page's calls answering null and refused. slot has to
// outlive the page. Returns an empty string, or what went wrong.
std::string installWake(JSGlobalContextRef, std::unique_ptr<Wake::Service>* slot, BridgeCalls* = nullptr);
// Gives the window.wiiu installBridge put on this page community: revival, name and pending read community's,
// and post() hands it the post, whose answers come back through *notify, protected, for the caller
// to unprotect and to hand each result to notifyCommunity. community has to outlive the page. Returns
// an empty string, or what went wrong, in which case *notify is null.
std::string installCommunity(JSGlobalContextRef, Community::Service* community, JSObjectRef* notify, BridgeCalls* = nullptr);
// Settles the page's Promise for result's request through the notify function installCommunity
// handed back. Returns an empty string, or what it threw.
std::string notifyCommunity(JSGlobalContextRef, JSObjectRef notify, const Community::Result& result);
// Sends window the "wiiucommunitypending" event with pending through the same notify function.
// Returns an empty string, or what it threw.
std::string notifyCommunityPending(JSGlobalContextRef, JSObjectRef notify, bool pending);
// Gives the window.wiiu installBridge put on this page trailer: resolve(), step() and cancel() hand
// *send the JSON TrailerBridge.h's script made. It has to outlive the page. Returns an empty string,
// or what went wrong.
std::string installTrailer(JSGlobalContextRef, std::function<void(const std::string&)>* send, BridgeCalls* = nullptr);

// Gives the window.wiiu installBridge put on this page videoplayer. The page's calls go to **driver,
// which is read at each call and may be null, so a page that outlives its driver gets answers of
// nothing; the pointer to it has to outlive the page. Returns an empty string, or what went wrong.
std::string installVideoMode(JSGlobalContextRef, VideoMode::Driver* const* driver, BridgeCalls* = nullptr);
// Gives the window.wiiu installBridge put on this page sound: play() and mute() call *sounds, read
// at each call, so a View that takes its Sounds off leaves the page's calls doing nothing. slot has
// to outlive the page. Returns an empty string, or what went wrong.
std::string installSound(JSGlobalContextRef, Sounds** slot, const std::vector<std::string>& names, BridgeCalls* = nullptr);

// Gives the window.wiiu installBridge put on this page input: remotes() and rumble() call *remotes,
// read at each call, as installSound does. slot has to outlive the page. Returns an empty string, or
// what went wrong.
std::string installInput(JSGlobalContextRef, Remotes** slot, const std::vector<std::string>& patterns, BridgeCalls* = nullptr);
// Gives the window.wiiu installBridge put on this page idle: state, keepAwake() and setCard() call
// *slot, read at each call, so a View that takes its Idle off leaves state "active" and the calls
// doing nothing. slot has to outlive the page. *notify gets the function that runs the page's
// onchange and "wiiuidle" event, protected, for the caller to unprotect. Returns an empty string,
// or what went wrong, in which case *notify is null.
std::string installIdle(JSGlobalContextRef, Idle** slot, JSObjectRef* notify, BridgeCalls* = nullptr);

// Gives the window.wiiu installBridge put on this page cookies: clearHost() runs deleteHostData and
// signInAllowed() asks signInAllowed, both from BiscottiBrowsing.h. sealed says whether the jar is
// sealed. Returns an empty string, or what went wrong.
std::string installCookies(JSGlobalContextRef, bool sealed);

// Calls the notify function installIdle handed back with state. Returns an empty string, or what
// it threw.
std::string notifyIdle(JSGlobalContextRef, JSObjectRef notify, const std::string& state);

// Gives the page navigator.mediaSession and MediaMetadata, unless it has them already. *actions gets
// the actions with a page handler, comma separated, each time one is set or cleared, so it has to
// outlive the page. *run gets the function runMediaSession() calls, protected, for the caller to
// unprotect. Returns an empty string, or what went wrong, in which case *run is null; a navigator
// that has its own mediaSession is no error and leaves *run null.
std::string installMediaSession(JSGlobalContextRef, std::string* actions, JSObjectRef* run, BridgeCalls* = nullptr);

// Calls the page's handler for action through the run function installMediaSession handed back,
// with amount when it's 0 or more: seekTime for seekto, seekOffset for the others. *handled says whether the page had one. Returns an empty
// string, or what the handler threw.
std::string runMediaSession(JSGlobalContextRef, JSObjectRef run, const std::string& action, double amount, bool* handled);

// The hosts mapHost() has sent elsewhere, in the order it was told.
const std::vector<std::string>& mappedHosts();

} // namespace Biscotti
