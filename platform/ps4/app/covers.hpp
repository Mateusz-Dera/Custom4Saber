#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "bscs/http_client.hpp"

// Cover pictures for the lists and the details screen: fetched once, kept as JPEG files in a
// cache folder and decoded on a background thread.
// Optional trace of the first few cover loads, for the log.
extern void (*coverTrace)(const char* step, const std::string& what);

struct Picture {
    int w = 0, h = 0;
    std::vector<uint32_t> px;  // 0xFFRRGGBB, row by row
};

struct Cover {
    Picture small;  // kSmall x kSmall, for list rows
    Picture large;  // kLarge x kLarge, for the details screen
    uint64_t lastUsed = 0;
};

class CoverCache {
public:
    static constexpr int kSmall = 80, kLarge = 440;

    // `cacheDir` is created when missing.
    CoverCache(bscs::HttpClient& http, std::string cacheDir);

    // Cover of a BeatSaver map; `key` is the map hash and names the cached file. Returns null
    // while the picture is not ready (the first call queues it) or when it cannot be loaded.
    std::shared_ptr<const Cover> remote(const std::string& key, const std::string& url);
    // Cover from a file on the console, e.g. the cover of an installed song.
    std::shared_ptr<const Cover> local(const std::string& key, const std::string& path);

private:
    struct Request {
        std::string key, source;
        bool isFile = false;
    };
    std::shared_ptr<const Cover> find(const Request& r);
    void run();
    std::shared_ptr<Cover> load(const Request& r);

    bscs::HttpClient& http_;
    std::string dir_;
    std::mutex mu_;
    std::map<std::string, std::shared_ptr<Cover>> ready_;
    std::set<std::string> queued_, failed_;
    std::vector<Request> stack_;  // newest request is served first: it is the one on screen
    uint64_t tick_ = 0;
};
