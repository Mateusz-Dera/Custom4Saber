#pragma once
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "bscs/common.hpp"

namespace bscs {

struct DifficultyRef {
    std::string difficulty;
    int rank = 0;
    std::string beatmapFile;
    std::string lightshowFile;  // v4 only, empty otherwise
    double njs = 0;
};

struct ParsedInfo {
    std::string songName, songSubName, songAuthor, mapper, songFile, coverFile, environment;
    double bpm = 0, previewStart = 0, previewDuration = 10, shuffle = 0, shufflePeriod = 0.5;
    double songTimeOffset = 0;  // v2 "_songTimeOffset" (seconds); v4 has none -> 0
    std::vector<DifficultyRef> standard;  // sorted by rank
};

// Parses a BeatSaver Info.dat (v2.0.x, v2.1.x, v4.x). `audioData` is only used for
// v4 (variable-tempo detection) and may be nullptr. Never throws.
Expected<ParsedInfo> parseInfo(const nlohmann::json& info, const nlohmann::json* audioData);

// Emits the game's own Info.dat ("1.0.0"). `songFile`/`coverFile` override the names.
nlohmann::json toGameInfo(const ParsedInfo& info, const std::string& songFile,
                          const std::string& coverFile);

// Maps an environment name to one known by the game; unknown -> "DefaultEnvironment".
std::string mapEnvironment(const std::string& name);

}  // namespace bscs
