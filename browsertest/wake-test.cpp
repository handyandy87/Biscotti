// Mac and CI checks for Wake: the magic packet bytes against known vectors, hex both ways, what
// send() refuses (packet, port, address, network, rate, socket) and what it lets through, the rate
// window sliding, and a loopback send through real sockets.
//
//   make wake-test

#include "Wake.h"
#include "wake-fakes.h"

#include <arpa/inet.h>
#include <cstdio>
#include <memory>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

using namespace Biscotti::Wake;
static int failures;

static bool check(bool ok, const char* name, const std::string& detail = { })
{
    printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, detail.empty() ? "" : ": ", detail.c_str());
    if (!ok)
        ++failures;
    return ok;
}

// Six 0xFF bytes and sixteen copies of mac, written out as hex with no code shared with Wake.
static std::string vector(const std::string& macHex)
{
    std::string out = "ffffffffffff";
    for (int i = 0; i < 16; ++i)
        out += macHex;
    return out;
}

static void packets()
{
    // The vector for 00:11:22:33:44:55 is the one the format's description gives: 6 x FF, then the
    // MAC 16 times.
    auto packet = magicPacket("00:11:22:33:44:55");
    check(packet.size() == 102, "magic packet is 102 bytes", std::to_string(packet.size()));
    check(toHex(packet) == vector("001122334455"), "magic packet for 00:11:22:33:44:55");
    check(toHex(magicPacket("AA-BB-CC-DD-EE-FF")) == vector("aabbccddeeff"), "dashes and capitals");
    check(toHex(magicPacket("a1b2c3d4e5f6")) == vector("a1b2c3d4e5f6"), "no separators");
    check(toHex(magicPacket("00:00:00:00:00:00")) == vector("000000000000"), "all zero MAC");
    check(toHex(magicPacket("ff:ff:ff:ff:ff:ff")) == vector("ffffffffffff"), "all FF MAC");
    for (const char* bad : { "", "00:11:22:33:44", "00:11:22:33:44:55:66", "00:11:22:33:44:5g", "0011.2233.4455", "00:11:22:33:44:5", "00::11:22:33:44:55",
             "00:11:22:33:44:55 " })
        check(magicPacket(bad).empty(), "bad MAC refused", bad);

    check(toHex(std::string("\x00\xff\x10", 3)) == "00ff10", "toHex");
    check(fromHex("00FF10") == std::string("\x00\xff\x10", 3), "fromHex takes capitals");
    check(fromHex("0").empty() && fromHex("zz").empty(), "fromHex refuses odd length and non-hex");
    check(isMagicPacket(packet), "isMagicPacket accepts the packet");
    auto flipped = packet;
    flipped[101] ^= 1;
    check(!isMagicPacket(flipped), "one byte of the last copy off");
    flipped = packet;
    flipped[5] = 0;
    check(!isMagicPacket(flipped), "a byte of the header off");
    check(!isMagicPacket(packet + "x") && !isMagicPacket(packet.substr(0, 101)), "wrong length");
    check(isMagicPacket(std::string(102, '\xff')), "all FF is a magic packet for FF:FF:FF:FF:FF:FF");

    uint32_t a = 0;
    check(parseAddress("192.168.1.255", a) && a == 0xc0a801ff, "parseAddress");
    check(parseAddress("255.255.255.255", a) && a == 0xffffffff, "parseAddress all ones");
    for (const char* bad : { "", "1.2.3", "1.2.3.4.5", "256.1.1.1", "1.2.3.4 ", " 1.2.3.4", "a.b.c.d", "1..2.3", "1.2.3.1234", "01234.1.1.1" })
        check(!parseAddress(bad, a), "bad address refused", bad);
}

static void sends()
{
    auto hex = vector("001122334455");
    auto script = std::make_shared<Script>();
    auto wake = service(script);
    std::vector<std::string> lines;
    wake->setLog([&](const std::string& line) { lines.push_back(line); });

    check(wake->send("192.168.1.255", 9, hex) == Refusal::None, "send to the subnet broadcast on 9");
    check(script->sent.size() == 1 && script->sent[0].address == 0xc0a801ff && script->sent[0].port == 9, "went to 192.168.1.255:9");
    check(script->sent[0].bytes == fromHex(hex) && script->sent[0].bytes.size() == 102, "the datagram is the packet, 102 bytes");
    check(script->sockets == 1 && script->closed == 1, "socket opened and closed", std::to_string(script->sockets) + "/" + std::to_string(script->closed));
    check(lines.size() == 1 && lines[0].find("1 of 10") != std::string::npos && lines[0].find("0011") == std::string::npos, "log line has no MAC",
        lines.empty() ? "" : lines[0]);
    check(wake->send("255.255.255.255", 7, hex) == Refusal::None, "send to 255.255.255.255 on 7");
    check(script->sent.size() == 2 && script->sent[1].address == 0xffffffff && script->sent[1].port == 7, "went to 255.255.255.255:7");

    for (uint16_t port : { 0, 6, 8, 10, 80, 7359, 65535 }) {
        check(wake->send("192.168.1.255", port, hex) == Refusal::Port, "port refused", std::to_string(port));
    }
    for (const char* address : { "192.168.1.20", "192.168.1.161", "192.168.1.1", "192.168.1.254", "192.168.2.255", "10.0.0.255", "8.8.8.8", "0.0.0.0",
             "127.0.0.1", "224.0.0.1", "192.168.1.0", "192.168.1.256", "example.com", "", "192.168.1.255 ", "192.168.1.255:9" })
        check(wake->send(address, 9, hex) == Refusal::Address, "address refused", address);
    check(wake->send("192.168.1.255", 9, "") == Refusal::Packet, "empty packet refused");
    check(wake->send("192.168.1.255", 9, hex.substr(0, 200)) == Refusal::Packet, "short packet refused");
    check(wake->send("192.168.1.255", 9, hex + "00") == Refusal::Packet, "long packet refused");
    auto bad = hex;
    bad[100] = '0';
    bad[101] = '1';
    check(wake->send("192.168.1.255", 9, bad) == Refusal::Packet, "packet that isn't a magic packet refused");
    auto notHex = hex;
    notHex[3] = 'x';
    check(wake->send("192.168.1.255", 9, notHex) == Refusal::Packet, "non-hex refused");
    check(wake->send("192.168.1.255", 9, std::string(204, 'f')) == Refusal::None, "FF:FF:FF:FF:FF:FF is a legal packet");
    check(script->sent.size() == 3, "refusals sent nothing", std::to_string(script->sent.size()));

    // The console's own address is refused even where it's the broadcast of a /32.
    script->network = { true, kConsole, 0xffffffff };
    check(wake->send("192.168.1.20", 9, hex) == Refusal::Address, "a /32 gives no broadcast to the console's own address");
    check(wake->send("255.255.255.255", 9, hex) == Refusal::None, "the limited broadcast still goes on a /32");
    // A wider subnet moves the broadcast address.
    script->network = { true, kConsole, 0xffff0000 };
    wake = service(script);
    check(wake->send("192.168.255.255", 9, hex) == Refusal::None, "/16 broadcast is 192.168.255.255");
    check(wake->send("192.168.1.255", 9, hex) == Refusal::Address, "the /24 one isn't the /16's broadcast");
    // The network down.
    script->network = { false, 0, 0 };
    check(wake->send("255.255.255.255", 9, hex) == Refusal::Network, "network down");
    script->network = { true, 0, kMask };
    check(wake->send("255.255.255.255", 9, hex) == Refusal::Network, "no address");
    script->network = { true, kConsole, 0 };
    check(wake->send("255.255.255.255", 9, hex) == Refusal::Network, "no mask");
    script->network = { true, kConsole, kMask };

    // No socket, and a send that fails.
    script->openFails = true;
    check(wake->send("255.255.255.255", 9, hex) == Refusal::Socket, "no socket");
    script->openFails = false;
    script->sendFails = true;
    check(wake->send("255.255.255.255", 9, hex) == Refusal::Socket, "send fails");
    script->sendFails = false;
    check(script->closed == script->sockets + 1, "every socket that was tried was closed",
        std::to_string(script->sockets) + "/" + std::to_string(script->closed));

    Service::Info info;
    check(wake->info(info) && info.address == "192.168.1.20" && info.netmask == "255.255.255.0" && info.broadcast == "192.168.1.255", "info",
        info.address + " " + info.netmask + " " + info.broadcast);
    script->network = { false, 0, 0 };
    check(!wake->info(info), "info with the network down");
}

static void rate()
{
    auto hex = vector("001122334455");
    auto script = std::make_shared<Script>();
    auto wake = service(script);
    for (int i = 0; i < 10; ++i) {
        script->now += 1000;
        if (wake->send("255.255.255.255", 9, hex) != Refusal::None) {
            check(false, "ten sends in a minute go through", std::to_string(i));
            return;
        }
    }
    check(true, "ten sends in a minute go through");
    script->now += 1000;
    check(wake->send("255.255.255.255", 9, hex) == Refusal::Rate, "the eleventh is refused");
    check(script->sent.size() == 10, "and sends nothing", std::to_string(script->sent.size()));
    // The first of the ten went at t+1000. 60 s after that it leaves the window.
    script->now = 100000 + 1000 + 59999;
    check(wake->send("255.255.255.255", 9, hex) == Refusal::Rate, "59.999 s after the first, still refused");
    script->now = 100000 + 1000 + 60000;
    check(wake->send("255.255.255.255", 9, hex) == Refusal::None, "60 s after the first, one frees up");
    check(wake->send("255.255.255.255", 9, hex) == Refusal::Rate, "only one");
    // Refused sends don't count against the window.
    auto other = service(script);
    script->now += 100000;
    for (int i = 0; i < 30; ++i)
        other->send("8.8.8.8", 9, hex);
    check(other->send("255.255.255.255", 9, hex) == Refusal::None, "refused sends use none of the allowance");
    auto tight = service(script, Limits { 2 });
    script->now += 100000;
    check(tight->send("255.255.255.255", 9, hex) == Refusal::None && tight->send("255.255.255.255", 9, hex) == Refusal::None
            && tight->send("255.255.255.255", 9, hex) == Refusal::Rate,
        "a limit of 2");
}

// A real socket: the system platform's sockets, with the packet going to the loopback listener. Only
// the socket path is real here; the destination rules need a broadcast address, so this sends
// through the socket class directly, the way Service does.
static void loopback()
{
    int listener = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in local { };
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (listener < 0 || bind(listener, reinterpret_cast<sockaddr*>(&local), sizeof(local)) < 0) {
        check(false, "loopback listener");
        return;
    }
    socklen_t length = sizeof(local);
    getsockname(listener, reinterpret_cast<sockaddr*>(&local), &length);
    auto platform = D::systemPlatform();
    auto socket = platform->socket();
    auto packet = magicPacket("00:11:22:33:44:55");
    bool sent = socket->open() && socket->send(0x7f000001, ntohs(local.sin_port), packet);
    check(sent, "system socket sends");
    pollfd waiting { listener, POLLIN, 0 };
    char buffer[256];
    ssize_t got = poll(&waiting, 1, 2000) > 0 ? recv(listener, buffer, sizeof(buffer), 0) : -1;
    check(got == 102 && packet == std::string(buffer, 102), "the listener got the 102 bytes", std::to_string(got));
    socket->close();
    close(listener);
}

int main()
{
    packets();
    sends();
    rate();
    loopback();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
