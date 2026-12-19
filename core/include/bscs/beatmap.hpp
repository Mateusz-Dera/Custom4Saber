#pragma once
#include <cstddef>
#include <nlohmann/json.hpp>

#include "bscs/common.hpp"

namespace bscs {

struct BeatmapStats {
    size_t notes = 0, bombs = 0, obstacles = 0, events = 0, dropped = 0;
};

struct ConvertedBeatmap {
    nlohmann::json json;
    BeatmapStats stats;
};

// Converts a v2.x / v3.x / v4.x difficulty into the "2.0.0" format read by
// Beat Saber PS4 v1.00. `lightshow` is only used for v4 (may be nullptr).
// Never throws; returns err::kUnsupportedFormat for unknown/missing versions.
Expected<ConvertedBeatmap> convertBeatmap(const nlohmann::json& difficulty,
                                          const nlohmann::json* lightshow, double baseBpm);

}  // namespace bscs
