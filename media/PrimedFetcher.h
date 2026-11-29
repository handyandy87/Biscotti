// The HLS stream's fetcher in FfmpegBackend, answering from what's here already where it can: the
// probe's master and media playlist, and a master or a playlist that has ended, which say the same
// the next time a seek starts the stream over. Everything else goes to the real fetcher.
//
// Internal.

#pragma once

#include "Fetcher.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace Media {

class PrimedFetcher final : public Fetcher {
public:
    explicit PrimedFetcher(Fetcher& fetcher)
        : m_fetcher(fetcher)
    {
    }

    // body answers the next request for url, and with keep every one after it too, as if it came
    // from answeredFrom after redirects (empty for url itself).
    void prime(const std::string& url, const std::string& body, bool keep, const std::string& answeredFrom = { })
    {
        std::lock_guard<std::mutex> locker(m_lock);
        put(url, std::vector<uint8_t>(body.begin(), body.end()), answeredFrom, keep);
    }

    void clear()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_answers.clear();
        m_masterReady = true;
    }

    // The stream starts over: the next request for a kept master is answered from it. Any after
    // that go to the real fetcher, since the stream asks a master again to renew its URLs.
    void startOver()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_masterReady = true;
    }

    Response get(const std::string& url, const std::atomic<bool>& stop) override { return getLimited(url, { }, stop); }

    Response getLimited(const std::string& url, const Limits& limits, const std::atomic<bool>& stop) override
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            for (auto answer = m_answers.begin(); answer != m_answers.end(); ++answer) {
                if (answer->url != url || (answer->master && !m_masterReady))
                    continue;
                Response response;
                response.status = 200;
                response.body = answer->body;
                response.url = answer->from;
                if (answer->master)
                    m_masterReady = false;
                if (!answer->keep)
                    m_answers.erase(answer);
                return response;
            }
        }
        Response response = m_fetcher.getLimited(url, limits, stop);
        static const char kHeader[] = "#EXTM3U";
        bool playlist = response.ok() && response.body.size() >= 7 && std::equal(kHeader, kHeader + 7, response.body.begin());
        if (playlist && (contains(response.body, "#EXT-X-STREAM-INF:") || contains(response.body, "#EXT-X-ENDLIST"))) {
            std::lock_guard<std::mutex> locker(m_lock);
            put(url, response.body, response.url, true);
        }
        return response;
    }

    // Ranges are segments, which never get kept.
    Response getRange(const std::string& url, uint64_t offset, uint64_t length, const std::atomic<bool>& stop) override
    {
        return m_fetcher.getRange(url, offset, length, stop);
    }

    Response getRangeLimited(const std::string& url, uint64_t offset, uint64_t length, const Limits& limits,
        const std::atomic<bool>& stop) override
    {
        return m_fetcher.getRangeLimited(url, offset, length, limits, stop);
    }

private:
    // Finished media playlists kept, besides the master.
    static constexpr size_t kKeptPlaylists = 3;

    struct Answer {
        std::string url;
        std::vector<uint8_t> body;
        std::string from;
        bool keep { false };
        bool master { false };
    };

    static bool contains(const std::vector<uint8_t>& body, const char* text)
    {
        size_t length = strlen(text);
        return std::search(body.begin(), body.end(), text, text + length) != body.end();
    }

    // Under m_lock. The oldest media playlist kept goes when there are too many.
    void put(const std::string& url, std::vector<uint8_t> body, const std::string& from, bool keep)
    {
        m_answers.erase(std::remove_if(m_answers.begin(), m_answers.end(), [&](const Answer& answer) { return answer.url == url; }),
            m_answers.end());
        Answer answer { url, std::move(body), from, keep, false };
        answer.master = contains(answer.body, "#EXT-X-STREAM-INF:");
        size_t media = std::count_if(m_answers.begin(), m_answers.end(), [](const Answer& kept) { return kept.keep && !kept.master; });
        if (keep && !answer.master && media >= kKeptPlaylists) {
            auto oldest = std::find_if(m_answers.begin(), m_answers.end(), [](const Answer& kept) { return kept.keep && !kept.master; });
            m_answers.erase(oldest);
        }
        m_answers.push_back(std::move(answer));
    }

    Fetcher& m_fetcher;
    std::mutex m_lock;
    std::vector<Answer> m_answers;
    bool m_masterReady { true };
};

} // namespace Media
