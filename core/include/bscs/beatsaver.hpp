#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "bscs/common.hpp"
#include "bscs/http_client.hpp"

namespace bscs {

enum class SortOrder { Relevance, Rating, Latest };

struct MapSummary {
    std::string id, hash, name, songName, songSubName, songAuthor, mapper, downloadUrl, coverUrl,
        previewUrl;
    double bpm = 0;
    int durationSec = 0;
    int ratingPercent = 0;
    std::vector<std::string> difficulties;  // Standard only, ordered Easy..ExpertPlus
    std::vector<std::string> tags;          // BeatSaver tag slugs, e.g. "tech", "anime"
    bool requiresMods = false;  // a Standard difficulty needs Noodle Extensions: not installable
    bool experimental = false;  // a Standard difficulty needs Mapping Extensions: experimental support
};

nlohmann::json toJson(const MapSummary&);
std::optional<MapSummary> mapSummaryFromJson(const nlohmann::json&);

inline constexpr const char* kBeatSaverApi = "https://api.beatsaver.com";
// The HttpClient implementation must send this as the User-Agent header.
inline constexpr const char* kUserAgent = "Custom4Saber/0.1";

// GET /search/text/{page}?q=...&order=Relevance|Rating|Latest[&tags=a,b]
// A map must carry every tag in `tags`. Tags that are not plain slugs are left out.
std::string searchUrl(const std::string& query, SortOrder order, int page,
                      const std::vector<std::string>& tags = {});
Expected<std::vector<MapSummary>> parseSearch(std::string_view body);    // field "docs"
Expected<MapSummary> parseMap(std::string_view body);                    // err::kNotFound if unusable
Expected<std::vector<MapSummary>> parseMapsByIds(std::string_view body); // object {id: map}

class BeatSaverClient {
public:
    explicit BeatSaverClient(HttpClient& http) : http_(http) {}
    // Fails with err::kRateLimited when BeatSaver answers 429.
    Expected<std::vector<MapSummary>> search(const std::string& query, SortOrder order, int page,
                                             const std::vector<std::string>& tags = {});
    Expected<MapSummary> map(const std::string& id);
    Expected<std::vector<MapSummary>> maps(const std::vector<std::string>& ids);  // 50 per request

private:
    HttpClient& http_;
};

}  // namespace bscs
