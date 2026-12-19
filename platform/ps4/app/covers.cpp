#include "covers.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <utility>

#include "bscs/package.hpp"
#include "bscs/fs.hpp"
#include "thread.hpp"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#include <stb_image.h>

namespace {

constexpr size_t kMaxReady = 160;         // decoded covers kept in memory (about 0.8 MiB each)
constexpr size_t kMaxFileBytes = 4 << 20;  // a cover larger than this is not a cover

// Area-averaging shrink or bilinear stretch of an RGBA image to size x size, as 0x00RRGGBB.
Picture scaled(const unsigned char* rgba, int w, int h, int size) {
    Picture out;
    out.w = out.h = size;
    out.px.resize(static_cast<size_t>(size) * size);
    for (int y = 0; y < size; ++y) {
        int y0 = y * h / size, y1 = std::max(y0 + 1, (y + 1) * h / size);
        for (int x = 0; x < size; ++x) {
            int x0 = x * w / size, x1 = std::max(x0 + 1, (x + 1) * w / size);
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int sy = y0; sy < y1 && sy < h; ++sy)
                for (int sx = x0; sx < x1 && sx < w; ++sx) {
                    const unsigned char* p = rgba + (static_cast<size_t>(sy) * w + sx) * 4;
                    r += p[0];
                    g += p[1];
                    b += p[2];
                    ++n;
                }
            if (n == 0) n = 1;
            out.px[static_cast<size_t>(y) * size + x] = 0xFF000000u | ((r / n) << 16) | ((g / n) << 8) | (b / n);
        }
    }
    return out;
}

// Smooth enlargement (bilinear) for the details screen.
Picture enlarged(const unsigned char* rgba, int w, int h, int size) {
    if (w >= size && h >= size) return scaled(rgba, w, h, size);
    Picture out;
    out.w = out.h = size;
    out.px.resize(static_cast<size_t>(size) * size);
    for (int y = 0; y < size; ++y) {
        int fy = y * (h - 1) * 256 / std::max(size - 1, 1);
        int y0 = fy >> 8, y1 = std::min(y0 + 1, h - 1), wy = fy & 255;
        for (int x = 0; x < size; ++x) {
            int fx = x * (w - 1) * 256 / std::max(size - 1, 1);
            int x0 = fx >> 8, x1 = std::min(x0 + 1, w - 1), wx = fx & 255;
            uint32_t c[3];
            for (int k = 0; k < 3; ++k) {
                int a = rgba[(static_cast<size_t>(y0) * w + x0) * 4 + k], b = rgba[(static_cast<size_t>(y0) * w + x1) * 4 + k];
                int d = rgba[(static_cast<size_t>(y1) * w + x0) * 4 + k], e = rgba[(static_cast<size_t>(y1) * w + x1) * 4 + k];
                int top = a * (256 - wx) + b * wx, bottom = d * (256 - wx) + e * wx;
                c[k] = static_cast<uint32_t>((top * (256 - wy) + bottom * wy) >> 16);
            }
            out.px[static_cast<size_t>(y) * size + x] = 0xFF000000u | (c[0] << 16) | (c[1] << 8) | c[2];
        }
    }
    return out;
}

}  // namespace

void (*coverTrace)(const char* step, const std::string& what) = nullptr;

namespace {
// The first few covers are traced step by step, to find a failing step from the log.
int g_traced = 0;
void trace(const char* step, const std::string& what) {
    if (coverTrace && g_traced < 3) coverTrace(step, what);
}
}  // namespace

CoverCache::CoverCache(bscs::HttpClient& http, std::string cacheDir) : http_(http), dir_(std::move(cacheDir)) {
    bscs::fs::makeDirs(dir_);
    bscs::Thread([this] { run(); }).detach();
}

std::shared_ptr<const Cover> CoverCache::remote(const std::string& key, const std::string& url) {
    if (!bscs::isValidHash(key) || url.compare(0, 8, "https://") != 0) return nullptr;
    return find(Request{key, url, false});
}

std::shared_ptr<const Cover> CoverCache::local(const std::string& key, const std::string& path) {
    if (key.empty() || path.empty()) return nullptr;
    return find(Request{"file:" + key, path, true});
}

std::shared_ptr<const Cover> CoverCache::find(const Request& r) {
    std::lock_guard<std::mutex> lock(mu_);
    ++tick_;
    auto it = ready_.find(r.key);
    if (it != ready_.end()) {
        it->second->lastUsed = tick_;
        return it->second;
    }
    if (failed_.count(r.key)) return nullptr;
    if (queued_.insert(r.key).second) {
        stack_.push_back(r);
    } else {
        // Asked for again: move it to the top, so what is on screen now loads first.
        auto pos = std::find_if(stack_.begin(), stack_.end(), [&](const Request& q) { return q.key == r.key; });
        if (pos != stack_.end() && pos + 1 != stack_.end()) std::rotate(pos, pos + 1, stack_.end());
    }
    return nullptr;
}

std::shared_ptr<Cover> CoverCache::load(const Request& r) {
    trace("load", r.key);
    std::string bytes;
    if (r.isFile) {
        if (auto data = bscs::fs::readFile(r.source)) bytes = std::move(*data);
    } else {
        const std::string file = bscs::fs::join(dir_, r.key + ".jpg");
        if (auto data = bscs::fs::readFile(file)) {
            bytes = std::move(*data);
        } else {
            trace("fetch", r.source);
            bscs::HttpResult res = http_.get(r.source);
            trace("fetched", std::to_string(res.status) + " " + std::to_string(res.body.size()) + " B " + res.error);
            if (res.status != 200 || res.body.empty() || res.body.size() > kMaxFileBytes) return nullptr;
            bytes = std::move(res.body);
            bscs::fs::writeFile(file, bytes);
        }
    }
    if (bytes.empty() || bytes.size() > kMaxFileBytes) return nullptr;
    trace("decode", std::to_string(bytes.size()) + " B");
    int w = 0, h = 0, comp = 0;
    unsigned char* rgba = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(bytes.data()),
                                                static_cast<int>(bytes.size()), &w, &h, &comp, 4);
    trace("decoded", rgba ? std::to_string(w) + "x" + std::to_string(h) : std::string("failed: ") + stbi_failure_reason());
    if (!rgba) return nullptr;
    std::shared_ptr<Cover> cover;
    if (w > 0 && h > 0 && w <= 4096 && h <= 4096) {
        cover = std::make_shared<Cover>();
        cover->small = scaled(rgba, w, h, kSmall);
        cover->large = enlarged(rgba, w, h, kLarge);
    }
    stbi_image_free(rgba);
    trace("ready", r.key);
    ++g_traced;
    return cover;
}

void CoverCache::run() {
    {
        int local = 0;
        char where[40];
        std::snprintf(where, sizeof(where), "stack near %p", static_cast<void*>(&local));
        trace("thread", where);
    }
    for (;;) {
        Request r;
        bool have = false;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!stack_.empty()) {
                r = stack_.back();
                stack_.pop_back();
                have = true;
            }
        }
        if (!have) {
            usleep(50000);
            continue;
        }
        std::shared_ptr<Cover> cover = load(r);
        std::lock_guard<std::mutex> lock(mu_);
        queued_.erase(r.key);
        if (!cover) {
            failed_.insert(r.key);
            continue;
        }
        cover->lastUsed = ++tick_;
        ready_[r.key] = std::move(cover);
        while (ready_.size() > kMaxReady) {
            auto oldest = ready_.begin();
            for (auto it = ready_.begin(); it != ready_.end(); ++it)
                if (it->second->lastUsed < oldest->second->lastUsed) oldest = it;
            ready_.erase(oldest);
        }
    }
}
