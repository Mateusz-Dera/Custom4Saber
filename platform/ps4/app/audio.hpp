#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

#include "bscs/http_client.hpp"

// Optional diagnostics: called with one line per step of a preview.
extern void (*audioTrace)(const char* line);

// Plays the short MP3 preview of a map: download, decode and output on a background thread.
class PreviewPlayer {
public:
    enum class State { Idle, Loading, Playing, Failed };

    explicit PreviewPlayer(bscs::HttpClient& http) : http_(http) {}

    // Starts the preview at `url`; a preview that is already playing is stopped first.
    void play(const std::string& url);
    void stop();
    State state() const { return state_.load(); }
    // Played and total time of the current preview in milliseconds; both 0 unless Playing.
    uint32_t positionMs() const { return positionMs_.load(); }
    uint32_t durationMs() const { return durationMs_.load(); }
    // URL given to the last play(); empty after stop().
    std::string url() const;

private:
    void run(std::string url, uint64_t generation);

    bscs::HttpClient& http_;
    mutable std::mutex mu_;
    std::string url_;
    std::atomic<uint64_t> generation_{0};  // bumped by play() and stop(); a running thread then ends
    std::atomic<State> state_{State::Idle};
    std::atomic<uint32_t> positionMs_{0}, durationMs_{0};
};
