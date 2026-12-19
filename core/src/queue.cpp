#include "bscs/queue.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

#include <nlohmann/json.hpp>

#include "bscs/fs.hpp"

namespace bscs {
namespace {

using json = nlohmann::json;

constexpr int kStateVersion = 1;

// received*100/total clamped to 0..100, without overflowing for huge sizes. total > 0.
int percent(uint64_t received, uint64_t total) {
    if (received >= total) return 100;
    if (received <= UINT64_MAX / 100) return static_cast<int>(received * 100 / total);
    return static_cast<int>(std::min<uint64_t>(received / (total / 100), 100));
}

std::string getStr(const json& o, const char* key) {
    auto it = o.find(key);
    return (it != o.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

}  // namespace

const char* toString(GameState s) {
    switch (s) {
        case GameState::Off: return "off";
        case GameState::Menu: return "menu";
        case GameState::Song: return "song";
    }
    return "off";
}

const char* toString(JobPhase p) {
    switch (p) {
        case JobPhase::Waiting: return "waiting";
        case JobPhase::Downloading: return "downloading";
        case JobPhase::Converting: return "converting";
        case JobPhase::Error: return "error";
    }
    return "waiting";
}

SongMeta toSourceMeta(const MapSummary& map) {
    SongMeta s;
    s.id = map.id;
    s.hash = map.hash;
    s.durationSec = map.durationSec;
    s.songName = map.songName;
    s.songSubName = map.songSubName;
    s.songAuthor = map.songAuthor;
    s.mapper = map.mapper;
    return s;
}

DownloadQueue::DownloadQueue(HttpClient& http, Installer install, std::string statePath)
    : http_(http), install_(std::move(install)), statePath_(std::move(statePath)) {}

std::vector<DownloadQueue::Entry>::iterator DownloadQueue::findId(const std::string& id) {
    return std::find_if(entries_.begin(), entries_.end(),
                        [&](const Entry& e) { return e.job.map.id == id; });
}

std::vector<DownloadQueue::Entry>::iterator DownloadQueue::findKey(uint64_t key) {
    return std::find_if(entries_.begin(), entries_.end(),
                        [&](const Entry& e) { return e.key == key; });
}

void DownloadQueue::saveLocked() {
    try {
        json list = json::array();
        for (const auto& e : entries_) {
            const bool failed = e.job.phase == JobPhase::Error;
            json j = json::object();
            j["map"] = toJson(e.job.map);
            j["phase"] = failed ? "error" : "waiting";  // in-flight jobs restart as waiting
            j["error"] = failed ? e.job.error : std::string();
            list.push_back(std::move(j));
        }
        json doc = json::object();
        doc["version"] = kStateVersion;
        doc["jobs"] = std::move(list);
        // Best effort: on failure the queue keeps working from memory.
        fs::writeFile(statePath_, doc.dump(-1, ' ', false, json::error_handler_t::replace));
    } catch (...) {
    }
}

bool DownloadQueue::enqueue(const MapSummary& map) {
    if (!isValidMapId(map.id)) return false;
    std::lock_guard<std::mutex> l(mu_);
    if (findId(map.id) != entries_.end()) return false;
    Entry e;
    e.job.map = map;
    e.key = nextKey_++;
    entries_.push_back(std::move(e));
    saveLocked();
    return true;
}

bool DownloadQueue::cancel(const std::string& id) {
    std::lock_guard<std::mutex> l(mu_);
    auto it = findId(id);
    if (it == entries_.end() || it->job.phase == JobPhase::Converting) return false;
    // A Downloading job's transfer sees the missing key and aborts (see runOnce).
    entries_.erase(it);
    saveLocked();
    return true;
}

bool DownloadQueue::retry(const std::string& id) {
    std::lock_guard<std::mutex> l(mu_);
    auto it = findId(id);
    if (it == entries_.end() || it->job.phase != JobPhase::Error) return false;
    it->job.phase = JobPhase::Waiting;
    it->job.progress = 0;
    it->job.error.clear();
    saveLocked();
    return true;
}

std::vector<Job> DownloadQueue::jobs() const {
    std::lock_guard<std::mutex> l(mu_);
    std::vector<Job> out;
    out.reserve(entries_.size());
    for (const auto& e : entries_) out.push_back(e.job);
    return out;
}

void DownloadQueue::setGameState(GameState s) {
    std::lock_guard<std::mutex> l(mu_);
    state_ = s;
}

GameState DownloadQueue::gameState() const {
    std::lock_guard<std::mutex> l(mu_);
    return state_;
}

bool DownloadQueue::runOnce() {
    // 1. Take the oldest Waiting job. The job is identified by its key from here on, so a
    //    cancel + re-enqueue of the same id is not mistaken for this transfer.
    uint64_t key = 0;
    MapSummary map;
    {
        std::lock_guard<std::mutex> l(mu_);
        if (state_ == GameState::Song) return false;
        auto it = std::find_if(entries_.begin(), entries_.end(),
                               [](const Entry& e) { return e.job.phase == JobPhase::Waiting; });
        if (it == entries_.end()) return false;
        map = it->job.map;
        key = it->key;
        it->job.phase = JobPhase::Downloading;
        it->job.progress = 0;
        saveLocked();
    }

    // Back to Waiting (requires mu_); used when a song starts before the install.
    auto requeueLocked = [this](std::vector<Entry>::iterator it) {
        it->job.phase = JobPhase::Waiting;
        it->job.progress = 0;
        saveLocked();
    };

    // 2. Download without holding mu_. The callback aborts when the job was cancelled or a
    //    song started; `interrupted` (guarded by mu_) remembers the latter.
    bool interrupted = false;
    ProgressFn progress = [this, key, &interrupted](uint64_t received, uint64_t total) {
        std::lock_guard<std::mutex> l(mu_);
        auto it = findKey(key);
        if (it == entries_.end()) return false;
        if (state_ == GameState::Song) {
            interrupted = true;
            return false;
        }
        if (total > 0) it->job.progress = percent(received, total);
        return true;
    };
    HttpResult res;
    bool threw = false;
    try {
        res = http_.get(map.downloadUrl, progress);
    } catch (...) {
        threw = true;
    }

    // 3. Decide by queue state first: once an abort was requested the body is unusable,
    //    whatever the client returned.
    {
        std::lock_guard<std::mutex> l(mu_);
        auto it = findKey(key);
        if (it == entries_.end()) return true;  // cancelled: discard
        if (interrupted || state_ == GameState::Song) {
            requeueLocked(it);
            return false;
        }
        if (threw || res.status != 200) {
            it->job.phase = JobPhase::Error;
            it->job.progress = 0;
            it->job.error = err::kDownloadFailed;
            saveLocked();
            return true;
        }
    }

    // 4. Install under the install mutex (lock order: installMu_ before mu_). The phase
    //    becomes Converting only while installMu_ is held, so withInstallLock never sees a
    //    Converting job and can still cancel a downloaded one.
    std::unique_lock<std::mutex> installLock(installMu_);
    {
        std::lock_guard<std::mutex> l(mu_);
        auto it = findKey(key);
        if (it == entries_.end()) return true;  // cancelled while waiting for the lock
        if (state_ == GameState::Song) {
            requeueLocked(it);
            return false;
        }
        it->job.phase = JobPhase::Converting;
        saveLocked();
    }
    Expected<SongMeta> result;
    try {
        result = install_(std::string_view(res.body), map);
    } catch (...) {
        result = Expected<SongMeta>::fail(err::kUnsupportedFormat);
    }
    res = HttpResult();  // free the zip before running the callback

    bool installed = static_cast<bool>(result);
    {
        std::lock_guard<std::mutex> l(mu_);
        auto it = findKey(key);  // still there: Converting jobs cannot be cancelled
        if (it != entries_.end()) {
            if (installed) {
                entries_.erase(it);
            } else {
                it->job.phase = JobPhase::Error;
                it->job.progress = 0;
                it->job.error = result.error.empty() ? err::kUnsupportedFormat : result.error;
            }
            saveLocked();
        }
    }
    installLock.unlock();

    // 5. Notify outside all queue locks.
    if (installed && onInstalled) {
        try {
            onInstalled(*result.value);
        } catch (...) {
        }
    }
    return true;
}

void DownloadQueue::load() {
    try {
        auto text = fs::readFile(statePath_);
        if (!text) return;
        json doc = json::parse(*text, nullptr, /*allow_exceptions=*/false);
        if (!doc.is_object()) return;  // also covers a discarded (unparseable) document
        auto version = doc.find("version");
        if (version == doc.end() || !version->is_number_integer() ||
            version->get<int64_t>() != kStateVersion)
            return;
        auto list = doc.find("jobs");
        if (list == doc.end() || !list->is_array()) return;

        std::lock_guard<std::mutex> l(mu_);
        for (const auto& item : *list) {
            if (!item.is_object()) continue;
            auto m = item.find("map");
            if (m == item.end()) continue;
            auto map = mapSummaryFromJson(*m);  // validates id and hash
            if (!map || findId(map->id) != entries_.end()) continue;
            Entry e;
            e.job.map = std::move(*map);
            if (getStr(item, "phase") == "error") {
                e.job.phase = JobPhase::Error;
                e.job.error = getStr(item, "error");
            }
            e.key = nextKey_++;
            entries_.push_back(std::move(e));
        }
    } catch (...) {
    }
}

void DownloadQueue::withInstallLock(const std::function<void()>& fn) {
    std::lock_guard<std::mutex> l(installMu_);
    try {
        if (fn) fn();
    } catch (...) {
    }
}

}  // namespace bscs
