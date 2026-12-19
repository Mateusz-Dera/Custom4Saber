#include "bscs/http_guard.hpp"

#include <thread>
#include <utility>

namespace bscs {

GuardedHttpClient::GuardedHttpClient(HttpClient& inner, std::string apiPrefix)
    : GuardedHttpClient(inner, std::move(apiPrefix), Options{}) {}

GuardedHttpClient::GuardedHttpClient(HttpClient& inner, std::string apiPrefix, Options options)
    : inner_(inner), apiPrefix_(std::move(apiPrefix)), opt_(std::move(options)) {
    if (!opt_.sleep) opt_.sleep = [](std::chrono::milliseconds d) { std::this_thread::sleep_for(d); };
}

int GuardedHttpClient::backoffSecondsLeft() const {
    std::lock_guard<std::mutex> lock(mu_);
    auto left = std::chrono::duration_cast<std::chrono::seconds>(blockedUntil_ - opt_.now()).count();
    return left > 0 ? static_cast<int>(left) + 1 : 0;
}

HttpResult GuardedHttpClient::get(const std::string& url, const ProgressFn& progress) {
    if (url.compare(0, apiPrefix_.size(), apiPrefix_) != 0) return inner_.get(url, progress);

    auto fromCache = [&](HttpResult& out) {
        const auto now = opt_.now();
        for (auto it = cache_.begin(); it != cache_.end(); ++it) {
            if (it->url != url) continue;
            if (now - it->at > opt_.cacheFor) {
                cache_.erase(it);
                return false;
            }
            out = it->result;
            return true;
        }
        return false;
    };
    auto blocked = [&] { return opt_.now() < blockedUntil_; };
    HttpResult out;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (fromCache(out)) return out;
    }

    std::lock_guard<std::mutex> send(sendMu_);
    std::chrono::milliseconds wait{0};
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (fromCache(out)) return out;  // another thread fetched it while this one waited
        if (blocked()) {
            out.status = 429;
            return out;
        }
        if (sentAny_) {
            auto since = std::chrono::duration_cast<std::chrono::milliseconds>(opt_.now() - lastSent_);
            if (since < opt_.minInterval) wait = opt_.minInterval - since;
        }
    }
    if (wait.count() > 0) opt_.sleep(wait);
    {
        std::lock_guard<std::mutex> lock(mu_);
        lastSent_ = opt_.now();
        sentAny_ = true;
    }
    out = inner_.get(url, progress);

    std::lock_guard<std::mutex> lock(mu_);
    if (out.status == 429) {
        blockedUntil_ = opt_.now() + opt_.backoff;
    } else if (out.status == 200) {
        cache_.push_front(Entry{url, out, opt_.now()});
        while (cache_.size() > opt_.cacheEntries) cache_.pop_back();
    }
    return out;
}

}  // namespace bscs
