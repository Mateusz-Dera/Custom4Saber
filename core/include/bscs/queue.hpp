#pragma once
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "bscs/beatsaver.hpp"
#include "bscs/common.hpp"
#include "bscs/http_client.hpp"
#include "bscs/package.hpp"

namespace bscs {

enum class GameState { Off, Menu, Song };
enum class JobPhase { Waiting, Downloading, Converting, Error };

const char* toString(GameState);  // "off", "menu", "song"
const char* toString(JobPhase);   // "waiting", "downloading", "converting", "error"

struct Job {
    MapSummary map;
    JobPhase phase = JobPhase::Waiting;
    int progress = 0;   // 0..100 while downloading
    std::string error;  // err:: code when phase == Error
};

// Download + install queue. Downloads and installs only while the game state is not Song;
// a download in flight when Song starts is aborted and goes back to Waiting.
//
// Threads: every method is thread-safe. Intended use is one worker thread calling
// runOnce() in a loop while other threads call the rest. The state mutex is never held
// while downloading or installing; installs are serialized by a separate install mutex
// (see withInstallLock). Lock order: install mutex before state mutex.
//
// Every change of the job list or of a job's phase/error rewrites `statePath` atomically
// as {"version":1,"jobs":[{"map":..., "phase":"waiting|error", "error":"..."}]}
// (Downloading/Converting are saved as waiting; progress is not saved). The write happens
// under the state mutex, which keeps writes ordered.
//
// No public method lets an exception escape: exceptions from the HTTP client, the
// installer, onInstalled and withInstallLock's fn are caught, and JSON handling never
// throws. (Allocation failure in the queue's own bookkeeping is not handled, as elsewhere
// in the core.)
class DownloadQueue {
public:
    using Installer = std::function<Expected<SongMeta>(std::string_view zip, const MapSummary&)>;

    DownloadQueue(HttpClient& http, Installer install, std::string statePath);  // <root>/queue.json

    // Appends a Waiting job. False when the id is invalid or already queued (any phase).
    bool enqueue(const MapSummary& map);
    // Removes a Waiting, Downloading or Error job (an in-flight download is aborted and its
    // result discarded). False for a Converting job (an install cannot be interrupted) or
    // an unknown id.
    bool cancel(const std::string& id);
    // Error -> Waiting (error cleared). False for any other phase or an unknown id.
    bool retry(const std::string& id);
    // Snapshot in insertion order.
    std::vector<Job> jobs() const;

    void setGameState(GameState s);
    GameState gameState() const;

    // Processes the oldest Waiting job (Error jobs are skipped until retry): download,
    // install, remove on success. Returns false when there was nothing to do, when the
    // game state is Song, or when the download was interrupted because Song started
    // (that job goes back to Waiting with progress 0); true otherwise. HTTP status != 200
    // -> Error "download_failed"; installer failure -> Error with the installer's code.
    bool runOnce();

    // Restores Waiting/Error jobs from statePath. A missing or corrupt file means nothing
    // is restored; entries with invalid maps or duplicate ids are skipped. Call once at
    // startup, before enqueue() and before the worker starts.
    void load();

    // Runs fn while holding the install mutex, so it never overlaps an install (and no job
    // is Converting while fn runs). Use it to delete songs. Exceptions from fn are
    // swallowed. Must not be called from inside the installer.
    void withInstallLock(const std::function<void()>& fn);

    // Called after a successful install, once the job has been removed, outside all
    // queue locks. Set it before the worker thread starts.
    std::function<void(const SongMeta&)> onInstalled;

private:
    struct Entry {
        Job job;
        uint64_t key = 0;  // unique per enqueue; tells a re-enqueued job from a cancelled one
    };

    std::vector<Entry>::iterator findId(const std::string& id);
    std::vector<Entry>::iterator findKey(uint64_t key);
    void saveLocked();  // requires mu_

    HttpClient& http_;
    Installer install_;
    std::string statePath_;

    mutable std::mutex mu_;   // guards everything below
    std::mutex installMu_;    // held around the installer call and by withInstallLock
    std::vector<Entry> entries_;
    uint64_t nextKey_ = 1;
    GameState state_ = GameState::Off;
};

// Installer input built from a queued map: id, hash, durationSec and display names.
SongMeta toSourceMeta(const MapSummary& map);

}  // namespace bscs
