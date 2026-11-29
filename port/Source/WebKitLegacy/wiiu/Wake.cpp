#include "Wake.h"

#include <algorithm>

namespace Biscotti {
namespace Wake {

const char* refusalName(Refusal refusal)
{
    switch (refusal) {
    case Refusal::None:
        return "";
    case Refusal::Port:
        return "port";
    case Refusal::Address:
        return "address";
    case Refusal::Packet:
        return "packet";
    case Refusal::Rate:
        return "rate";
    case Refusal::Network:
        return "network";
    case Refusal::Socket:
        return "socket";
    }
    return "socket";
}

static int hexValue(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

std::string magicPacket(const std::string& mac)
{
    std::string address;
    size_t i = 0;
    for (int byte = 0; byte < 6; ++byte) {
        if (byte && i < mac.size() && (mac[i] == ':' || mac[i] == '-'))
            ++i;
        if (i + 2 > mac.size())
            return { };
        int high = hexValue(mac[i]);
        int low = hexValue(mac[i + 1]);
        if (high < 0 || low < 0)
            return { };
        address += static_cast<char>(high * 16 + low);
        i += 2;
    }
    if (i != mac.size())
        return { };
    std::string packet(6, '\xff');
    for (int copy = 0; copy < 16; ++copy)
        packet += address;
    return packet;
}

std::string toHex(const std::string& bytes)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

std::string fromHex(const std::string& hex)
{
    if (hex.size() % 2)
        return { };
    std::string out;
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        int high = hexValue(hex[i]);
        int low = hexValue(hex[i + 1]);
        if (high < 0 || low < 0)
            return { };
        out += static_cast<char>(high * 16 + low);
    }
    return out;
}

bool isMagicPacket(const std::string& bytes)
{
    if (bytes.size() != kPacketSize)
        return false;
    for (size_t i = 0; i < 6; ++i) {
        if (static_cast<unsigned char>(bytes[i]) != 0xff)
            return false;
    }
    for (size_t copy = 1; copy < 16; ++copy) {
        if (bytes.compare(6 + copy * 6, 6, bytes, 6, 6))
            return false;
    }
    return true;
}

bool parseAddress(const std::string& text, uint32_t& address)
{
    uint32_t value = 0;
    size_t i = 0;
    for (int part = 0; part < 4; ++part) {
        if (part) {
            if (i >= text.size() || text[i] != '.')
                return false;
            ++i;
        }
        size_t start = i;
        unsigned number = 0;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9' && i - start < 4) {
            number = number * 10 + static_cast<unsigned>(text[i] - '0');
            ++i;
        }
        if (i == start || i - start > 3 || number > 255)
            return false;
        value = (value << 8) | number;
    }
    if (i != text.size())
        return false;
    address = value;
    return true;
}

Service::Service(Limits limits, PlatformFactory factory)
    : m_limits(limits)
    , m_factory(std::move(factory))
{
}

Service::~Service() = default;

Discovery::Platform& Service::platform()
{
    if (!m_platform)
        m_platform = m_factory();
    return *m_platform;
}

bool Service::info(Info& info)
{
    auto network = platform().network();
    if (!network.up || !network.address || !network.netmask)
        return false;
    info.address = Discovery::formatAddress(network.address);
    info.netmask = Discovery::formatAddress(network.netmask);
    info.broadcast = Discovery::formatAddress(network.address | ~network.netmask);
    return true;
}

Refusal Service::send(const std::string& address, uint16_t port, const std::string& hexPacket)
{
    auto refuse = [&](Refusal refusal) {
        if (m_log)
            m_log(std::string("wake: refused, ") + refusalName(refusal));
        return refusal;
    };

    if (hexPacket.size() != kPacketSize * 2 || !isMagicPacket(fromHex(hexPacket)))
        return refuse(Refusal::Packet);
    if (std::find(std::begin(kPorts), std::end(kPorts), port) == std::end(kPorts))
        return refuse(Refusal::Port);

    auto network = platform().network();
    if (!network.up || !network.address || !network.netmask)
        return refuse(Refusal::Network);

    uint32_t destination = 0;
    if (!parseAddress(address, destination) || destination == network.address || destination == kReceiver)
        return refuse(Refusal::Address);
    // Only a broadcast: the limited one, or the subnet's own.
    if (destination != 0xffffffff && destination != (network.address | ~network.netmask))
        return refuse(Refusal::Address);

    uint64_t now = platform().nowMs();
    while (!m_sent.empty() && now - m_sent.front() >= 60000)
        m_sent.pop_front();
    if (m_sent.size() >= m_limits.sendsPerMinute)
        return refuse(Refusal::Rate);
    m_sent.push_back(now);

    auto socket = platform().socket();
    bool sent = socket && socket->open() && socket->send(destination, port, fromHex(hexPacket));
    if (socket)
        socket->close();
    if (!sent)
        return refuse(Refusal::Socket);
    if (m_log)
        m_log("wake: sent " + std::to_string(kPacketSize) + " bytes to " + Discovery::formatAddress(destination) + ":" + std::to_string(port)
            + ", " + std::to_string(m_sent.size()) + " of " + std::to_string(m_limits.sendsPerMinute) + " this minute");
    return Refusal::None;
}

} // namespace Wake
} // namespace Biscotti
