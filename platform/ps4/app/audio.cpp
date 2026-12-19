#include "audio.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#include <orbis/AudioOut.h>

#include "thread.hpp"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#include <minimp3.h>

void (*audioTrace)(const char* line) = nullptr;

namespace {

void say(const char* step, long long a, long long b);

constexpr int kOutRate = 48000;  // the only rate the main audio port takes
constexpr int kGrain = 1024;     // frames per sceAudioOutOutput call
constexpr size_t kMaxSeconds = 60;

// Decodes a whole MP3 to interleaved stereo 16-bit at kOutRate.
std::vector<int16_t> decode(const std::string& mp3) {
    static mp3dec_t dec;
    mp3dec_init(&dec);
    std::vector<int16_t> pcm;  // stereo at the file's own rate
    int rate = 0;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(mp3.data());
    int left = static_cast<int>(mp3.size());
    std::vector<mp3d_sample_t> frame(MINIMP3_MAX_SAMPLES_PER_FRAME);
    while (left > 0) {
        mp3dec_frame_info_t info;
        int samples = mp3dec_decode_frame(&dec, p, left, frame.data(), &info);
        if (info.frame_bytes <= 0) break;
        p += info.frame_bytes;
        left -= info.frame_bytes;
        if (samples <= 0) continue;
        if (rate == 0) rate = info.hz;
        if (info.hz != rate) continue;
        for (int i = 0; i < samples; ++i) {
            int16_t l = frame[static_cast<size_t>(i) * info.channels];
            int16_t r = info.channels > 1 ? frame[static_cast<size_t>(i) * info.channels + 1] : l;
            pcm.push_back(l);
            pcm.push_back(r);
        }
        if (pcm.size() / 2 > kMaxSeconds * static_cast<size_t>(rate)) break;
    }
    if (rate <= 0 || pcm.empty()) return {};
    if (rate == kOutRate) return pcm;
    // Linear resampling: good enough for a short preview.
    const size_t inFrames = pcm.size() / 2;
    const size_t outFrames = inFrames * kOutRate / static_cast<size_t>(rate);
    std::vector<int16_t> out(outFrames * 2);
    for (size_t i = 0; i < outFrames; ++i) {
        const uint64_t pos = static_cast<uint64_t>(i) * static_cast<uint64_t>(rate) * 256 / kOutRate;
        const size_t a = static_cast<size_t>(pos >> 8), b = std::min(a + 1, inFrames - 1);
        const int w = static_cast<int>(pos & 255);
        for (int c = 0; c < 2; ++c)
            out[i * 2 + c] = static_cast<int16_t>((pcm[a * 2 + c] * (256 - w) + pcm[b * 2 + c] * w) >> 8);
    }
    return out;
}

void say(const char* step, long long a, long long b) {
    if (!audioTrace) return;
    char line[160];
    std::snprintf(line, sizeof(line), "%s %lld 0x%llX", step, a, static_cast<unsigned long long>(b) & 0xFFFFFFFFull);
    audioTrace(line);
}

}  // namespace

std::string PreviewPlayer::url() const {
    std::lock_guard<std::mutex> lock(mu_);
    return url_;
}

void PreviewPlayer::stop() {
    ++generation_;
    std::lock_guard<std::mutex> lock(mu_);
    url_.clear();
    state_ = State::Idle;
}

void PreviewPlayer::play(const std::string& url) {
    const uint64_t gen = ++generation_;
    {
        std::lock_guard<std::mutex> lock(mu_);
        url_ = url;
        state_ = State::Loading;
    }
    bscs::Thread([this, url, gen] { run(url, gen); }).detach();
}

void PreviewPlayer::run(std::string url, uint64_t gen) {
    auto current = [&] { return generation_.load() == gen; };
    auto finish = [&](State s) {
        std::lock_guard<std::mutex> lock(mu_);
        if (current()) state_ = s;
    };
    bscs::HttpResult res = http_.get(url, [&](uint64_t, uint64_t) { return current(); });
    say("fetched: status, bytes", res.status, static_cast<long long>(res.body.size()));
    if (!current()) return;
    if (res.status != 200 || res.body.empty()) return finish(State::Failed);
    std::vector<int16_t> pcm = decode(res.body);
    say("decoded: frames", static_cast<long long>(pcm.size() / 2), 0);
    if (pcm.empty()) return finish(State::Failed);
    if (!current()) return;

    // One port at a time: a previous preview may still be closing its own.
    static std::mutex portMu;
    std::lock_guard<std::mutex> port(portMu);
    if (!current()) return;
    static bool inited = false;
    if (!inited) {
        say("init: result", 0, sceAudioOutInit());
        inited = true;
    }
    // The main port belongs to the system user (255), not to the signed-in user.
    // Opening it with the signed-in user's id fails.
    int handle = sceAudioOutOpen(255, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, kGrain, kOutRate,
                                 ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    say("open: result", 0, handle);
    if (handle < 0) return finish(State::Failed);
    positionMs_ = 0;
    durationMs_ = static_cast<uint32_t>(pcm.size() / 2 * 1000 / kOutRate);
    finish(State::Playing);
    std::vector<int16_t> grain(kGrain * 2);
    for (size_t at = 0; at < pcm.size() && current(); at += grain.size()) {
        positionMs_ = static_cast<uint32_t>(at / 2 * 1000 / kOutRate);
        size_t n = std::min(grain.size(), pcm.size() - at);
        std::memcpy(grain.data(), pcm.data() + at, n * sizeof(int16_t));
        std::fill(grain.begin() + static_cast<long>(n), grain.end(), 0);
        if (sceAudioOutOutput(handle, grain.data()) < 0) break;
    }
    sceAudioOutOutput(handle, nullptr);  // wait for the last grain
    sceAudioOutClose(handle);
    if (current()) positionMs_ = durationMs_ = 0;
    finish(State::Idle);
}
