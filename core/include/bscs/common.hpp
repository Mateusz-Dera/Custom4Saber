#pragma once
#include <optional>
#include <string>
#include <utility>

namespace bscs {

// Minimal value-or-error-code result type (no exceptions).
template <class T>
struct Expected {
    std::optional<T> value;
    std::string error;  // one of the codes in bscs::err; empty on success

    static Expected ok(T v) {
        Expected e;
        e.value = std::move(v);
        return e;
    }
    static Expected fail(std::string code) {
        Expected e;
        e.error = std::move(code);
        return e;
    }
    explicit operator bool() const { return value.has_value(); }
};

// Error codes used across the core; the app shows them through the "error.<code>" texts.
namespace err {
inline constexpr const char* kUnsupportedFormat = "unsupported_format";
inline constexpr const char* kRequiresMods = "requires_mods";
inline constexpr const char* kNoStandard = "no_standard";
inline constexpr const char* kVariableTempoV4 = "variable_tempo_v4";
inline constexpr const char* kZipInvalid = "zip_invalid";
inline constexpr const char* kDownloadFailed = "download_failed";
inline constexpr const char* kDiskWriteFailed = "disk_write_failed";
inline constexpr const char* kUpstream = "beatsaver_unreachable";
inline constexpr const char* kNotFound = "not_found";
inline constexpr const char* kRateLimited = "rate_limited";
}  // namespace err

}  // namespace bscs
