#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <list>
#include <mutex>
#include <string>

#include "bscs/http_client.hpp"

namespace bscs {

// Keeps the load on the BeatSaver API low. Wraps another HttpClient and, for URLs of the API host
// only (file downloads from the CDN pass straight through):
//  - answers a repeated URL from memory for `cacheFor` (successful responses only);
//  - leaves at least `minInterval` between two requests;
//  - after a 429 answer sends nothing for `backoff` and answers 429 itself meanwhile.
// Thread-safe. API requests are sent one at a time.
class GuardedHttpClient : public HttpClient {
public:
    using Clock = std::chrono::steady_clock;
    struct Options {
        std::chrono::milliseconds minInterval{1000};
        std::chrono::seconds cacheFor{300};
        std::chrono::seconds backoff{60};
        size_t cacheEntries = 64;
        // Replaceable for tests.
        std::function<Clock::time_point()> now = [] { return Clock::now(); };
        std::function<void(std::chrono::milliseconds)> sleep;  // default: std::this_thread::sleep_for
    };

    GuardedHttpClient(HttpClient& inner, std::string apiPrefix);
    GuardedHttpClient(HttpClient& inner, std::string apiPrefix, Options options);

    HttpResult get(const std::string& url, const ProgressFn& progress = {}) override;

    // Seconds until API requests are sent again after a 429; 0 when not backing off.
    int backoffSecondsLeft() const;

private:
    struct Entry {
        std::string url;
        HttpResult result;
        Clock::time_point at;
    };
    HttpClient& inner_;
    std::string apiPrefix_;
    Options opt_;
    mutable std::mutex mu_;  // state below
    std::mutex sendMu_;      // one API request at a time
    std::list<Entry> cache_;  // newest first
    Clock::time_point lastSent_{};
    Clock::time_point blockedUntil_{};
    bool sentAny_ = false;
};

}  // namespace bscs
