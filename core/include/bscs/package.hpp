#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "bscs/common.hpp"

namespace bscs {

struct SongMeta {
    std::string id, hash, songName, songSubName, songAuthor, mapper, coverFile;
    double bpm = 0;
    int durationSec = 0;
    std::vector<std::string> difficulties;
    int64_t installedAt = 0;
    // Size of the installed folder excluding bscs.json itself.
    uint64_t sizeBytes = 0;
    // The user's own song, imported from a folder (not downloaded from BeatSaver).
    bool own = false;
};

inline constexpr const char* kMetaFile = "bscs.json";

// BeatSaver map id: [0-9a-zA-Z]{1,16}.
bool isValidMapId(std::string_view s);
// Version hash: [0-9a-fA-F]{1,64}.
bool isValidHash(std::string_view s);

nlohmann::json toJson(const SongMeta& m);
// Returns nullopt when id/hash are missing or invalid. Never throws.
std::optional<SongMeta> songMetaFromJson(const nlohmann::json& j);

// Installs a BeatSaver zip (untrusted) as a converted song folder
// `<root>/CustomLevels/<id>`, atomically (built in `<root>/tmp` first; a previous
// version is kept untouched on any failure). Callers must serialize installPackage and
// song deletion for the same root (no internal locking). `source` supplies id, hash and
// durationSec; all other fields come from Info.dat. Never throws.
//
// InstallMode::Convert (game 1.00) rewrites Info.dat and the beatmaps into the old game
// formats and keeps only the Standard characteristic. InstallMode::Raw (game 2.00, which
// parses BeatSaver formats itself) copies the files that sit next to Info.dat unchanged,
// under their original names; entries in sub-folders and names with unusual characters
// are skipped. Info.dat must still parse and name an audio file that is in the zip.
enum class InstallMode { Convert, Raw };
Expected<SongMeta> installPackage(std::string_view zipBytes, const SongMeta& source,
                                  const std::string& root,
                                  InstallMode mode = InstallMode::Convert);

}  // namespace bscs
