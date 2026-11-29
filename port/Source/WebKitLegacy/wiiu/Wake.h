/*
 * Wake: sends a Wake-on-LAN magic packet for a page. The page hands over a datagram it prepared,
 * as hex, an address and a port, and one UDP packet goes out from a socket that is closed again
 * right after. Plain C++ over the same Platform Discovery uses, so the Mac and CI run it too.
 * window.wiiu.wake is the page's side of it.
 *
 * What it sends: only a magic packet (6 bytes of 0xFF, then one MAC 16 times, 102 bytes), only
 * to port 7 or 9, only to 255.255.255.255 or the console's own subnet broadcast address, and no
 * more than Limits::sendsPerMinute in any 60 s. It never sends to the console's own address or
 * to kReceiver, and it does nothing while the network is down.
 *
 * Provisional.
 */

#pragma once

#include "Discovery.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>

namespace Biscotti {
namespace Wake {

// window.wiiu.wake.version and capabilities.wake.version. Goes up when what send() takes or what
// it answers changes.
constexpr int kVersion = 1;

constexpr size_t kPacketSize = 102;
constexpr uint16_t kPorts[] = { 7, 9 };
// 192.168.50.161, a host that never gets a packet from here, in host byte order.
constexpr uint32_t kReceiver = 0xc0a832a1;

struct Limits {
    unsigned sendsPerMinute { 10 };
};

enum class Refusal {
    None,
    // Not port 7 or 9.
    Port,
    // Not a broadcast address of the console's subnet, or the console's own or kReceiver.
    Address,
    // Not 102 bytes of hex that make a magic packet.
    Packet,
    // Limits::sendsPerMinute used up.
    Rate,
    // The console isn't connected.
    Network,
    // No socket to be had, or the send failed.
    Socket,
};
const char* refusalName(Refusal);

// The magic packet for mac, six bytes of hex with ":" or "-" between them or nothing, as the 102
// bytes. Empty when mac isn't one.
std::string magicPacket(const std::string& mac);
// bytes as lowercase hex, and hex back to bytes. Empty when hex has an odd length or a character
// that isn't a hex digit.
std::string toHex(const std::string& bytes);
std::string fromHex(const std::string& hex);
// Whether bytes is a magic packet.
bool isMagicPacket(const std::string& bytes);
// A dotted quad as an address in host byte order. False for anything else.
bool parseAddress(const std::string&, uint32_t&);

class Service {
public:
    using PlatformFactory = std::function<std::unique_ptr<Discovery::Platform>()>;
    explicit Service(Limits = { }, PlatformFactory = Discovery::systemPlatform);
    ~Service();

    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;

    // Sends one datagram, which has to be a magic packet as hex.
    Refusal send(const std::string& address, uint16_t port, const std::string& hexPacket);

    // The console's address, mask and broadcast address as dotted quads. False while the network is
    // down.
    struct Info {
        std::string address;
        std::string netmask;
        std::string broadcast;
    };
    bool info(Info&);

    void setLog(std::function<void(const std::string&)> log) { m_log = std::move(log); }

private:
    Discovery::Platform& platform();

    Limits m_limits;
    PlatformFactory m_factory;
    std::unique_ptr<Discovery::Platform> m_platform;
    std::function<void(const std::string&)> m_log;
    // When each send that got to the socket went, oldest first.
    std::deque<uint64_t> m_sent;
};

} // namespace Wake
} // namespace Biscotti
