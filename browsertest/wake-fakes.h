// Fakes for Wake's tests: a network, a clock and a socket that record what was sent.

#pragma once

#include "Wake.h"

#include <memory>
#include <string>
#include <vector>

namespace D = Biscotti::Discovery;

static constexpr uint32_t kConsole = 0xc0a80114; // 192.168.1.20
static constexpr uint32_t kMask = 0xffffff00;

struct Script {
    D::Network network { true, kConsole, kMask };
    bool openFails { false };
    bool sendFails { false };
    uint64_t now { 100000 };
    unsigned sockets { 0 };
    unsigned closed { 0 };
    struct Sent {
        uint32_t address;
        uint16_t port;
        std::string bytes;
    };
    std::vector<Sent> sent;
};

class FakeSocket final : public D::Socket {
public:
    explicit FakeSocket(std::shared_ptr<Script> script)
        : m_script(std::move(script))
    {
    }
    bool open() override
    {
        if (m_script->openFails)
            return false;
        ++m_script->sockets;
        return true;
    }
    bool send(uint32_t address, uint16_t port, const std::string& bytes) override
    {
        if (m_script->sendFails)
            return false;
        m_script->sent.push_back({ address, port, bytes });
        return true;
    }
    Receive receive(unsigned, size_t, std::string&, uint32_t&, uint16_t&) override { return Receive::Nothing; }
    void close() override { ++m_script->closed; }

private:
    std::shared_ptr<Script> m_script;
};

class FakePlatform final : public D::Platform {
public:
    explicit FakePlatform(std::shared_ptr<Script> script)
        : m_script(std::move(script))
    {
    }
    D::Network network() override { return m_script->network; }
    std::unique_ptr<D::Socket> socket() override { return std::make_unique<FakeSocket>(m_script); }
    uint64_t nowMs() override { return m_script->now; }

private:
    std::shared_ptr<Script> m_script;
};

static std::unique_ptr<Biscotti::Wake::Service> service(std::shared_ptr<Script> script, Biscotti::Wake::Limits limits = { })
{
    return std::make_unique<Biscotti::Wake::Service>(limits, [script] { return std::make_unique<FakePlatform>(script); });
}

