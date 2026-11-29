// The fetcher in ReplayFetcher.h.

#include "ReplayFetcher.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace Media {

namespace {

const char kFileScheme[] = "file://";

bool isFile(const std::string& url)
{
    return url.compare(0, sizeof(kFileScheme) - 1, kFileScheme) == 0;
}

bool readFile(const std::string& path, std::vector<uint8_t>& bytes)
{
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return false;
    bool ok = !fseek(file, 0, SEEK_END);
    long size = ok ? ftell(file) : -1;
    ok = size >= 0 && !fseek(file, 0, SEEK_SET);
    if (ok) {
        bytes.resize(static_cast<size_t>(size));
        ok = fread(bytes.data(), 1, bytes.size(), file) == bytes.size();
    }
    fclose(file);
    return ok;
}

double steadySeconds()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

ReplayFetcher::ReplayFetcher(std::string playlistUrl, size_t window, size_t start, std::function<double()> clock)
    : m_url(std::move(playlistUrl))
    , m_window(std::max<size_t>(window, 1))
    , m_start(std::min(std::max<size_t>(start, 1), m_window))
    , m_clock(clock ? std::move(clock) : steadySeconds)
{
}

bool ReplayFetcher::load(std::string& error)
{
    if (!isFile(m_url)) {
        error = "not a file:// URL";
        return false;
    }
    std::vector<uint8_t> bytes;
    if (!readFile(m_url.substr(sizeof(kFileScheme) - 1), bytes)) {
        error = "the playlist didn't read";
        return false;
    }
    if (!Hls::parseMedia(std::string(bytes.begin(), bytes.end()), m_url, m_clip, error))
        return false;
    if (m_clip.segments.empty()) {
        error = "the playlist lists no segments";
        return false;
    }
    m_files.clear();
    for (auto& segment : m_clip.segments) {
        for (auto* uri : { &segment.uri, &segment.init }) {
            if (uri->empty())
                continue;
            if (!isFile(*uri)) {
                error = *uri + " isn't a file";
                return false;
            }
            m_files[*uri] = uri->substr(sizeof(kFileScheme) - 1);
        }
    }
    return true;
}

double ReplayFetcher::duration() const
{
    double total = 0;
    for (auto& segment : m_clip.segments)
        total += segment.duration;
    return total;
}

size_t ReplayFetcher::listedAt(double seconds) const
{
    auto& segments = m_clip.segments;
    size_t listed = std::min(m_start, segments.size());
    // Each segment after those comes out its own duration after the one before it.
    double due = 0;
    while (listed < segments.size()) {
        due += segments[listed].duration;
        if (seconds < due)
            break;
        ++listed;
    }
    return listed;
}

std::string ReplayFetcher::playlistAt(double seconds) const
{
    auto& segments = m_clip.segments;
    size_t listed = listedAt(seconds);
    size_t first = listed > m_window ? listed - m_window : 0;
    double longest = m_clip.targetDuration;
    for (auto& segment : segments)
        longest = std::max(longest, segment.duration);

    char line[64];
    std::string text = "#EXTM3U\n";
    text += segments[0].init.empty() ? "#EXT-X-VERSION:3\n" : "#EXT-X-VERSION:6\n";
    snprintf(line, sizeof(line), "#EXT-X-TARGETDURATION:%.0f\n", std::ceil(longest));
    text += line;
    snprintf(line, sizeof(line), "#EXT-X-MEDIA-SEQUENCE:%llu\n", static_cast<unsigned long long>(segments[first].sequence));
    text += line;
    std::string init;
    for (size_t index = first; index < listed; ++index) {
        auto& segment = segments[index];
        if (segment.init != init && !segment.init.empty())
            text += "#EXT-X-MAP:URI=\"" + segment.init + "\"\n";
        init = segment.init;
        if (segment.discontinuity)
            text += "#EXT-X-DISCONTINUITY\n";
        // The title keeps a stitched ad flagged, since the cues aren't passed on.
        snprintf(line, sizeof(line), "#EXTINF:%.3f,%s\n", segment.duration, segment.ad ? "ad" : "live");
        text += line;
        text += segment.uri + "\n";
    }
    if (listed == segments.size())
        text += "#EXT-X-ENDLIST\n";
    return text;
}

Response ReplayFetcher::get(const std::string& url, const std::atomic<bool>& stop)
{
    Response response;
    if (stop) {
        response.error = "stopped";
        return response;
    }
    double started = m_clock();
    if (url == m_url) {
        double since;
        {
            std::lock_guard<std::mutex> locker(m_lock);
            if (!m_started) {
                m_started = true;
                m_startTime = started;
            }
            since = started - m_startTime;
        }
        std::string text = playlistAt(since);
        response.body.assign(text.begin(), text.end());
        response.status = 200;
    } else {
        auto file = m_files.find(url);
        if (file == m_files.end()) {
            response.status = 404;
            std::string text = "not in the clip";
            response.body.assign(text.begin(), text.end());
        } else if (readFile(file->second, response.body))
            response.status = 200;
        else {
            response.body.clear();
            response.error = file->second + " didn't read";
        }
    }
    response.firstByte = response.total = m_clock() - started;
    return response;
}

} // namespace Media
