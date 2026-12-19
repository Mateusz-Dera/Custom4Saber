#include "bscs/beatsaver.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "bscs/package.hpp"

namespace bscs {
namespace {

using json = nlohmann::json;

constexpr size_t kMaxIdsPerRequest = 50;  // documented max for /maps/ids/{ids}

const json* member(const json& o, const char* key) {
    if (!o.is_object()) return nullptr;
    auto it = o.find(key);
    return it == o.end() ? nullptr : &*it;
}

std::string getStr(const json& o, const char* key) {
    const json* v = member(o, key);
    return (v && v->is_string()) ? v->get<std::string>() : std::string();
}

double getNum(const json& o, const char* key, double fallback) {
    const json* v = member(o, key);
    if (!v || !v->is_number()) return fallback;
    double d = v->get<double>();
    return std::isfinite(d) ? d : fallback;
}

bool getBool(const json& o, const char* key) {
    const json* v = member(o, key);
    return v && v->is_boolean() && v->get<bool>();
}

int diffRank(const std::string& d) {
    static const char* const names[] = {"Easy", "Normal", "Hard", "Expert", "ExpertPlus"};
    for (int i = 0; i < 5; ++i)
        if (d == names[i]) return i;
    return -1;
}

const char* sortName(SortOrder o) {
    switch (o) {
        case SortOrder::Rating: return "Rating";
        case SortOrder::Latest: return "Latest";
        default: return "Relevance";
    }
}

std::string percentEncode(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '.' || c == '_' || c == '~') {
            out += static_cast<char>(c);
        } else {
            char buf[4];
            std::snprintf(buf, sizeof buf, "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

// Lower-case letters, digits and '-', at most 40 characters: the shape of every BeatSaver tag.
bool isTagSlug(const std::string& t) {
    if (t.empty() || t.size() > 40) return false;
    for (char c : t)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    return true;
}

// The "tags" array of `o`, keeping only plain slugs (at most 16).
std::vector<std::string> tagList(const json& o) {
    std::vector<std::string> out;
    if (const json* tags = member(o, "tags"); tags && tags->is_array())
        for (const auto& t : *tags)
            if (t.is_string() && isTagSlug(t.get<std::string>()) && out.size() < 16)
                out.push_back(t.get<std::string>());
    return out;
}

// nullopt if the map is unusable (no published version, invalid id/hash).
std::optional<MapSummary> mapFromApi(const json& m) {
    if (!m.is_object()) return std::nullopt;
    const json* versions = member(m, "versions");
    if (!versions || !versions->is_array()) return std::nullopt;
    const json* ver = nullptr;
    for (const auto& v : *versions)
        if (v.is_object() && getStr(v, "state") == "Published") {
            ver = &v;
            break;
        }
    if (!ver) return std::nullopt;

    MapSummary s;
    s.id = getStr(m, "id");
    s.hash = getStr(*ver, "hash");
    if (!isValidMapId(s.id) || !isValidHash(s.hash)) return std::nullopt;
    s.name = getStr(m, "name");
    s.tags = tagList(m);
    s.downloadUrl = getStr(*ver, "downloadURL");
    s.coverUrl = getStr(*ver, "coverURL");
    s.previewUrl = getStr(*ver, "previewURL");

    const json* meta = member(m, "metadata");
    const json* uploader = member(m, "uploader");
    if (meta) {
        s.songName = getStr(*meta, "songName");
        s.songSubName = getStr(*meta, "songSubName");
        s.songAuthor = getStr(*meta, "songAuthorName");
        s.mapper = getStr(*meta, "levelAuthorName");
        s.bpm = getNum(*meta, "bpm", 0);
        double dur = getNum(*meta, "duration", 0);
        s.durationSec = static_cast<int>(std::min(std::max(dur, 0.0), 1e9));
    }
    if (s.mapper.empty() && uploader) s.mapper = getStr(*uploader, "name");

    if (const json* stats = member(m, "stats")) {
        double r = std::round(getNum(*stats, "score", 0) * 100.0);
        s.ratingPercent = static_cast<int>(std::min(std::max(r, 0.0), 100.0));
    }

    bool seen[5] = {false, false, false, false, false};
    if (const json* diffs = member(*ver, "diffs"); diffs && diffs->is_array())
        for (const auto& d : *diffs) {
            if (!d.is_object() || getStr(d, "characteristic") != "Standard") continue;
            int r = diffRank(getStr(d, "difficulty"));
            if (r < 0) continue;
            seen[r] = true;
            if (getBool(d, "ne")) s.requiresMods = true;
            if (getBool(d, "me")) s.experimental = true;
        }
    static const char* const names[] = {"Easy", "Normal", "Hard", "Expert", "ExpertPlus"};
    for (int i = 0; i < 5; ++i)
        if (seen[i]) s.difficulties.push_back(names[i]);
    return s;
}

bool parseBody(std::string_view body, json& out) {
    out = json::parse(body.begin(), body.end(), nullptr, /*allow_exceptions=*/false);
    return !out.is_discarded();
}

Expected<std::vector<MapSummary>> fromList(const json& list) {
    std::vector<MapSummary> out;
    for (const auto& m : list)
        if (auto s = mapFromApi(m)) out.push_back(std::move(*s));
    return Expected<std::vector<MapSummary>>::ok(std::move(out));
}

}  // namespace

json toJson(const MapSummary& s) {
    return json{{"id", s.id},
                {"hash", s.hash},
                {"name", s.name},
                {"songName", s.songName},
                {"songSubName", s.songSubName},
                {"songAuthor", s.songAuthor},
                {"mapper", s.mapper},
                {"downloadUrl", s.downloadUrl},
                {"coverUrl", s.coverUrl},
                {"previewUrl", s.previewUrl},
                {"bpm", s.bpm},
                {"durationSec", s.durationSec},
                {"ratingPercent", s.ratingPercent},
                {"difficulties", s.difficulties},
                {"tags", s.tags},
                {"requiresMods", s.requiresMods},
                {"experimental", s.experimental}};
}

std::optional<MapSummary> mapSummaryFromJson(const json& j) {
    if (!j.is_object()) return std::nullopt;
    MapSummary s;
    s.id = getStr(j, "id");
    s.hash = getStr(j, "hash");
    if (!isValidMapId(s.id) || !isValidHash(s.hash)) return std::nullopt;
    s.name = getStr(j, "name");
    s.songName = getStr(j, "songName");
    s.songSubName = getStr(j, "songSubName");
    s.songAuthor = getStr(j, "songAuthor");
    s.mapper = getStr(j, "mapper");
    s.downloadUrl = getStr(j, "downloadUrl");
    s.coverUrl = getStr(j, "coverUrl");
    s.previewUrl = getStr(j, "previewUrl");
    s.bpm = getNum(j, "bpm", 0);
    s.durationSec = static_cast<int>(std::min(std::max(getNum(j, "durationSec", 0), 0.0), 1e9));
    s.ratingPercent = static_cast<int>(std::min(std::max(getNum(j, "ratingPercent", 0), 0.0), 100.0));
    s.requiresMods = getBool(j, "requiresMods");
    s.experimental = getBool(j, "experimental");
    if (const json* d = member(j, "difficulties"); d && d->is_array())
        for (const auto& e : *d)
            if (e.is_string()) s.difficulties.push_back(e.get<std::string>());
    s.tags = tagList(j);
    return s;
}

std::string searchUrl(const std::string& query, SortOrder order, int page,
                      const std::vector<std::string>& tags) {
    if (page < 0) page = 0;
    std::string url = std::string(kBeatSaverApi) + "/search/text/" + std::to_string(page) +
                      "?q=" + percentEncode(query) + "&order=" + sortName(order);
    std::string list;
    for (const auto& t : tags) {
        if (!isTagSlug(t)) continue;
        if (!list.empty()) list += ',';
        list += t;
    }
    if (!list.empty()) url += "&tags=" + list;
    return url;
}

Expected<std::vector<MapSummary>> parseSearch(std::string_view body) {
    json j;
    if (!parseBody(body, j)) return Expected<std::vector<MapSummary>>::fail(err::kUpstream);
    const json* docs = member(j, "docs");
    if (!docs || !docs->is_array()) return Expected<std::vector<MapSummary>>::fail(err::kUpstream);
    return fromList(*docs);
}

Expected<MapSummary> parseMap(std::string_view body) {
    json j;
    if (!parseBody(body, j) || !j.is_object()) return Expected<MapSummary>::fail(err::kUpstream);
    auto s = mapFromApi(j);
    if (!s) return Expected<MapSummary>::fail(err::kNotFound);
    return Expected<MapSummary>::ok(std::move(*s));
}

Expected<std::vector<MapSummary>> parseMapsByIds(std::string_view body) {
    json j;
    if (!parseBody(body, j) || !j.is_object())
        return Expected<std::vector<MapSummary>>::fail(err::kUpstream);
    std::vector<MapSummary> out;
    for (auto it = j.begin(); it != j.end(); ++it)
        if (auto s = mapFromApi(it.value())) out.push_back(std::move(*s));
    return Expected<std::vector<MapSummary>>::ok(std::move(out));
}

Expected<std::vector<MapSummary>> BeatSaverClient::search(const std::string& query, SortOrder order, int page,
                                                          const std::vector<std::string>& tags) {
    HttpResult r = http_.get(searchUrl(query, order, page, tags));
    if (r.status == 429) return Expected<std::vector<MapSummary>>::fail(err::kRateLimited);
    if (r.status != 200) return Expected<std::vector<MapSummary>>::fail(err::kUpstream);
    return parseSearch(r.body);
}

Expected<MapSummary> BeatSaverClient::map(const std::string& id) {
    if (!isValidMapId(id)) return Expected<MapSummary>::fail(err::kNotFound);
    HttpResult r = http_.get(std::string(kBeatSaverApi) + "/maps/id/" + id);
    if (r.status == 404) return Expected<MapSummary>::fail(err::kNotFound);
    if (r.status != 200) return Expected<MapSummary>::fail(err::kUpstream);
    return parseMap(r.body);
}

Expected<std::vector<MapSummary>> BeatSaverClient::maps(const std::vector<std::string>& ids) {
    std::vector<std::string> valid;
    std::set<std::string> seenIds;
    for (const auto& id : ids)
        if (isValidMapId(id) && seenIds.insert(id).second) valid.push_back(id);
    std::vector<MapSummary> out;
    for (size_t i = 0; i < valid.size(); i += kMaxIdsPerRequest) {
        std::string joined;
        for (size_t k = i; k < valid.size() && k < i + kMaxIdsPerRequest; ++k) {
            if (!joined.empty()) joined += ',';
            joined += valid[k];
        }
        HttpResult r = http_.get(std::string(kBeatSaverApi) + "/maps/ids/" + joined);
        if (r.status != 200) return Expected<std::vector<MapSummary>>::fail(err::kUpstream);
        auto part = parseMapsByIds(r.body);
        if (!part) return part;
        for (auto& s : *part.value) out.push_back(std::move(s));
    }
    return Expected<std::vector<MapSummary>>::ok(std::move(out));
}

}  // namespace bscs
