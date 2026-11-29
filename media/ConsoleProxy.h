// The proxy in the console's own network settings: whether it's on, its host and its port. Read
// once, on the first call. On the Mac it's off, and a test sets what it reads.
//
// CurlFetcher sends its requests through it when the caller set no proxy of its own.
//
// Provisional.

#pragma once

#include <functional>
#include <mutex>
#include <string>

#ifdef __WIIU__
#include <cstring>
#include <nn/ac.h>
#endif

namespace Biscotti::Net {

struct ConsoleProxy {
    bool enabled { false };
    std::string host;
    int port { 0 };

    // On, with a host and a port to send to.
    bool usable() const { return enabled && !host.empty() && port > 0 && port < 65536; }
    // "http://host:port" for curl, or empty when it isn't usable.
    std::string url() const { return usable() ? "http://" + host + ":" + std::to_string(port) : std::string(); }
};

namespace ConsoleProxyDetail {

struct State {
    std::mutex lock;
    std::function<ConsoleProxy()> source;
    bool read { false };
    ConsoleProxy value;
};

inline State& state()
{
    static State instance;
    return instance;
}

inline ConsoleProxy readSystem()
{
    ConsoleProxy proxy;
#ifdef __WIIU__
    // Left initialized, as the engine's network uses nn::ac too.
    static nn::ac::Config config;
    nn::ac::ConfigIdNum id;
    memset(&config, 0, sizeof(config));
    if (nn::ac::Initialize().IsSuccess() && nn::ac::GetStartupId(&id).IsSuccess() && nn::ac::ReadConfig(id, &config).IsSuccess()
        && config.proxy.use_proxy == NET_CONF_PROXY_ENABLED) {
        proxy.enabled = true;
        proxy.host.assign(config.proxy.host, strnlen(config.proxy.host, sizeof(config.proxy.host)));
        proxy.port = config.proxy.port;
    }
#endif
    return proxy;
}

} // namespace ConsoleProxyDetail

// The console's proxy settings. Off when they can't be read.
inline ConsoleProxy consoleProxy()
{
    auto& state = ConsoleProxyDetail::state();
    std::lock_guard<std::mutex> locker(state.lock);
    if (state.source)
        return state.source();
    if (!state.read) {
        state.value = ConsoleProxyDetail::readSystem();
        state.read = true;
    }
    return state.value;
}

// What consoleProxy() returns, for a test. Pass an empty function to put the system's back.
inline void setConsoleProxySource(std::function<ConsoleProxy()> source)
{
    auto& state = ConsoleProxyDetail::state();
    std::lock_guard<std::mutex> locker(state.lock);
    state.source = std::move(source);
}

} // namespace Biscotti::Net
