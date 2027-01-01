#include "PagePlayer.h"

#include "CurlFetcher.h"
#include "FfmpegBackend.h"
#include "HardwareH264.h"
#include "ProbeFetcher.h"
#include "Router.h"
#include "StreamPlayer.h"

#include <cstdlib>
#include <cstring>

namespace Media {

namespace {

bool routerWanted()
{
    const char* value = getenv("PLAYER_ROUTER");
    return !value || strcmp(value, "0");
}

// PLAYER_OPEN_STALL=<seconds> sets how long a file can open with nothing coming in, 0 for no limit.
double openStall()
{
    const char* value = getenv("PLAYER_OPEN_STALL");
    return value && *value ? atof(value) : FfmpegBackend::Options().openStall;
}

StreamPlayer::Options streamOptions(const PagePlayer::Options& options)
{
    StreamPlayer::Options out;
    out.caFile = options.caFile;
    out.userAgent = options.userAgent;
    out.log = options.log;
    out.dumpPath = options.dumpPath;
    out.maxPixelRate = options.maxPixelRate;
    return out;
}

} // namespace

std::unique_ptr<Router> makeRouter(const PagePlayer::Options& options, bool audioOnly)
{
    // The probe's requests look like the players' own: same roots, agent, limits and
    // socket setup.
    ScreenWake::setLog(options.log);
    CurlFetcher::Options fetcherOptions = probeFetcherOptions(options.caFile, options.userAgent);
    Router::Factory live;
    if (!audioOnly)
        live = [options] { return std::unique_ptr<Backend>(new StreamPlayer(streamOptions(options))); };
    auto vod = [options, audioOnly] {
        FfmpegBackend::Options vodOptions;
        vodOptions.caFile = options.caFile;
        vodOptions.userAgent = options.userAgent;
        vodOptions.log = options.log;
        vodOptions.audioOnly = audioOnly;
        vodOptions.openStall = openStall();
        vodOptions.limitFiles = options.fileMaxHeight > 0 && !audioOnly;
        vodOptions.fileLimits.maxHeight = options.fileMaxHeight;
        return std::unique_ptr<Backend>(new FfmpegBackend(std::move(vodOptions)));
    };
    return std::make_unique<Router>(std::make_unique<CurlFetcher>(std::move(fetcherOptions)), std::move(live),
        std::move(vod), options.log);
}

PagePlayer::PagePlayer(Options options)
{
    auto log = options.log;
    if (!routerWanted()) {
        m_streamPlayer = std::make_unique<StreamPlayer>(streamOptions(options));
        if (log)
            log("PLAYER_ROUTER=0: StreamPlayer plays every load");
        return;
    }

    m_router = makeRouter(options);
    Router* router = m_router.get();
    HardwareH264::shared().setForegroundListener(this, [router](bool foreground) {
        if (foreground)
            router->foregroundAcquired();
        else
            router->foregroundReleased();
    });
    if (log)
        log("router: live to StreamPlayer, the rest to FfmpegBackend");
}

PagePlayer::~PagePlayer()
{
    if (m_router)
        HardwareH264::shared().setForegroundListener(this, nullptr);
    m_router.reset();
    m_streamPlayer.reset();
    ScreenWake::shared().releaseAll();
}

Biscotti::Player& PagePlayer::player()
{
    if (m_router)
        return *m_router;
    return *m_streamPlayer;
}

Present::VideoSource& PagePlayer::videoSource()
{
    if (m_router)
        return *m_router;
    return *m_streamPlayer;
}

} // namespace Media
