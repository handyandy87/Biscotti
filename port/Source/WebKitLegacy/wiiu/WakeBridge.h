/*
 * window.wiiu.wake: Wake-on-LAN for a page, the script that builds the object from the two native
 * calls Bridge.cpp makes. capabilities.wake, from BridgeCapabilities.h, says whether a page has
 * it. Plain C++, so the Mac can test it.
 *
 *   wiiu.wake.version     1
 *   wiiu.wake.network()   the console's own network as { address, netmask, broadcast }, dotted
 *                         quads, or null while it isn't connected
 *   wiiu.wake.send(o)     sends o.packet, a magic packet as 204 hex digits, in one UDP datagram to
 *                         o.address, which has to be the subnet's broadcast address or
 *                         255.255.255.255, on port o.port, 7 or 9. Answers { ok, reason }, reason
 *                         "" when it went and "packet", "port", "address", "rate", "network" or
 *                         "socket" when it didn't. The engine allows 10 sends a minute.
 *
 * What the page passes is checked here and again in Wake.h, which has the last word.
 */

#pragma once

namespace Biscotti {

// A function of (wiiu, network, send) that puts wake on wiiu, frozen. network answers JSON text or
// "null", send takes address, port and packet and answers a refusal name or "". It runs before the
// page's scripts, so the builtins it keeps are the page's own untouched ones.
inline const char* wakeScript()
{
    return R"JS((function (wiiu, network, send) {
    var dotted = /^[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}$/;
    var packetPattern = /^[0-9a-fA-F]{204}$/;
    var matches = Function.prototype.call.bind(RegExp.prototype.test);
    var parse = JSON.parse;
    function refused(reason) {
        return { ok: false, reason: reason };
    }
    var wake = {};
    Object.defineProperties(wake, {
        version: { value: 1, enumerable: true },
        network: {
            value: function network_() {
                var text = network();
                if (typeof text !== "string")
                    return null;
                var info = parse(text);
                if (!info || typeof info !== "object")
                    return null;
                return { address: String(info.address), netmask: String(info.netmask), broadcast: String(info.broadcast) };
            },
            enumerable: true
        },
        send: {
            value: function send_(o) {
                if (!o || typeof o !== "object")
                    return refused("packet");
                var address = o.address;
                var port = o.port;
                var packet = o.packet;
                if (typeof packet !== "string" || !matches(packetPattern, packet))
                    return refused("packet");
                if (port !== 7 && port !== 9)
                    return refused("port");
                if (typeof address !== "string" || !matches(dotted, address))
                    return refused("address");
                var reason = send(address, port, packet);
                return reason === "" ? { ok: true, reason: "" } : refused(typeof reason === "string" ? reason : "socket");
            },
            enumerable: true
        }
    });
    Object.freeze(wake);
    Object.defineProperty(wiiu, "wake", { value: wake, enumerable: true });
}))JS";
}

} // namespace Biscotti
