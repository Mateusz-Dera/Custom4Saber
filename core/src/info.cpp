#include "bscs/info.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace bscs {
namespace {

using json = nlohmann::json;

const json* member(const json& o, const char* key) {
    if (!o.is_object()) return nullptr;
    auto it = o.find(key);
    return it == o.end() ? nullptr : &*it;
}

std::string getStr(const json& o, const char* key) {
    const json* v = member(o, key);
    return (v && v->is_string()) ? v->get<std::string>() : std::string();
}

// Optional number: absent/non-numeric/non-finite -> fallback.
double getNum(const json& o, const char* key, double fallback) {
    const json* v = member(o, key);
    if (!v || !v->is_number()) return fallback;
    double d = v->get<double>();
    return std::isfinite(d) ? d : fallback;
}

const json* getArr(const json& o, const char* key) {
    const json* v = member(o, key);
    return (v && v->is_array()) ? v : nullptr;
}

const json* getObj(const json& o, const char* key) {
    const json* v = member(o, key);
    return (v && v->is_object()) ? v : nullptr;
}

int rankFor(const std::string& d) {
    if (d == "Easy") return 1;
    if (d == "Normal") return 3;
    if (d == "Hard") return 5;
    if (d == "Expert") return 7;
    if (d == "ExpertPlus") return 9;
    return 0;
}

enum class Ver { None, V2, V4 };

Ver detectVersion(const json& info) {
    std::string v = getStr(info, "_version");
    if (v.empty()) v = getStr(info, "version");
    auto pre = [&](const char* p) { return v.rfind(p, 0) == 0; };
    if (pre("2.0.") || pre("2.1.")) return Ver::V2;
    if (pre("4.")) return Ver::V4;
    return Ver::None;
}

// Adds a difficulty unless unknown or a duplicate (first wins).
void addDifficulty(ParsedInfo& p, const std::string& name, DifficultyRef ref) {
    int rank = rankFor(name);
    if (rank == 0) return;
    for (const auto& d : p.standard)
        if (d.difficulty == name) return;
    ref.difficulty = name;
    ref.rank = rank;
    p.standard.push_back(std::move(ref));
}

}  // namespace

std::string mapEnvironment(const std::string& name) {
    static const char* const known[] = {"DefaultEnvironment", "TriangleEnvironment",
                                        "NiceEnvironment", "BigMirrorEnvironment"};
    for (const char* k : known)
        if (name == k) return name;
    return "DefaultEnvironment";
}

namespace {
// A difficulty is installable when it requires nothing, or only Mapping Extensions (experimental support).
bool blocksInstall(const json& requirements) {
    for (const auto& r : requirements)
        if (!r.is_string() || r.get<std::string>() != "Mapping Extensions") return true;
    return false;
}
}  // namespace

Expected<ParsedInfo> parseInfo(const json& info, const json* audioData) {
    try {
        using R = Expected<ParsedInfo>;
        if (!info.is_object()) return R::fail(err::kUnsupportedFormat);
        Ver ver = detectVersion(info);
        if (ver == Ver::None) return R::fail(err::kUnsupportedFormat);

        ParsedInfo p;
        bool sawRequired = false;

        if (ver == Ver::V2) {
            p.songName = getStr(info, "_songName");
            p.songSubName = getStr(info, "_songSubName");
            p.songAuthor = getStr(info, "_songAuthorName");
            p.mapper = getStr(info, "_levelAuthorName");
            p.songFile = getStr(info, "_songFilename");
            p.coverFile = getStr(info, "_coverImageFilename");
            p.environment = getStr(info, "_environmentName");
            p.bpm = getNum(info, "_beatsPerMinute", 0);
            p.songTimeOffset = getNum(info, "_songTimeOffset", 0);
            p.shuffle = getNum(info, "_shuffle", p.shuffle);
            p.shufflePeriod = getNum(info, "_shufflePeriod", p.shufflePeriod);
            p.previewStart = getNum(info, "_previewStartTime", p.previewStart);
            p.previewDuration = getNum(info, "_previewDuration", p.previewDuration);
            if (const json* sets = getArr(info, "_difficultyBeatmapSets")) {
                for (const auto& set : *sets) {
                    if (getStr(set, "_beatmapCharacteristicName") != "Standard") continue;
                    const json* maps = getArr(set, "_difficultyBeatmaps");
                    if (!maps) continue;
                    for (const auto& m : *maps) {
                        const json* cd = getObj(m, "_customData");
                        const json* req = cd ? getArr(*cd, "_requirements") : nullptr;
                        if (req && blocksInstall(*req)) {
                            sawRequired = true;
                            continue;
                        }
                        DifficultyRef ref;
                        ref.beatmapFile = getStr(m, "_beatmapFilename");
                        ref.njs = getNum(m, "_noteJumpMovementSpeed", 0);
                        addDifficulty(p, getStr(m, "_difficulty"), std::move(ref));
                    }
                }
            }
        } else {
            if (const json* song = getObj(info, "song")) {
                p.songName = getStr(*song, "title");
                p.songSubName = getStr(*song, "subTitle");
                p.songAuthor = getStr(*song, "author");
            }
            if (const json* audio = getObj(info, "audio")) {
                p.songFile = getStr(*audio, "songFilename");
                p.bpm = getNum(*audio, "bpm", 0);
                p.previewStart = getNum(*audio, "previewStartTime", p.previewStart);
                p.previewDuration = getNum(*audio, "previewDuration", p.previewDuration);
            }
            p.coverFile = getStr(info, "coverImageFilename");
            const json* envs = getArr(info, "environmentNames");
            bool mapperSet = false;
            if (const json* maps = getArr(info, "difficultyBeatmaps")) {
                for (const auto& m : *maps) {
                    if (getStr(m, "characteristic") != "Standard") continue;
                    const json* cd = getObj(m, "customData");
                    const json* req = cd ? getArr(*cd, "requirements") : nullptr;
                    if (req && blocksInstall(*req)) {
                        sawRequired = true;
                        continue;
                    }
                    if (!mapperSet) {
                        mapperSet = true;
                        if (const json* ba = getObj(m, "beatmapAuthors"))
                            if (const json* ms = getArr(*ba, "mappers")) {
                                std::string joined;
                                for (const auto& n : *ms) {
                                    if (!n.is_string()) continue;
                                    if (!joined.empty()) joined += ", ";
                                    joined += n.get<std::string>();
                                }
                                p.mapper = joined;
                            }
                        if (envs) {
                            double idx = getNum(m, "environmentNameIdx", 0);
                            if (idx >= 0 && idx < static_cast<double>(envs->size())) {
                                const json& e = (*envs)[static_cast<size_t>(idx)];
                                if (e.is_string()) p.environment = e.get<std::string>();
                            }
                        }
                    }
                    DifficultyRef ref;
                    ref.beatmapFile = getStr(m, "beatmapDataFilename");
                    ref.lightshowFile = getStr(m, "lightshowDataFilename");
                    ref.njs = getNum(m, "noteJumpMovementSpeed", 0);
                    addDifficulty(p, getStr(m, "difficulty"), std::move(ref));
                }
            }
            if (audioData) {
                const json* regions = getArr(*audioData, "bpmData");
                if (regions && regions->size() > 1) return R::fail(err::kVariableTempoV4);
            }
        }

        if (!std::isfinite(p.bpm) || p.bpm <= 0) return R::fail(err::kUnsupportedFormat);
        if (p.standard.empty()) return R::fail(sawRequired ? err::kRequiresMods : err::kNoStandard);
        std::stable_sort(p.standard.begin(), p.standard.end(),
                         [](const DifficultyRef& a, const DifficultyRef& b) { return a.rank < b.rank; });
        return R::ok(std::move(p));
    } catch (const json::exception&) {
        return Expected<ParsedInfo>::fail(err::kUnsupportedFormat);
    }
}

json toGameInfo(const ParsedInfo& info, const std::string& songFile, const std::string& coverFile) {
    json diffs = json::array();
    for (const auto& d : info.standard) {
        diffs.push_back({{"_difficulty", d.difficulty},
                         {"_difficultyRank", d.rank},
                         {"_beatmapFilename", d.difficulty + ".dat"},
                         {"_noteJumpMovementSpeed", d.njs}});
    }
    return json{{"_version", "1.0.0"},
                {"_songName", info.songName},
                {"_songSubName", info.songSubName},
                {"_songAuthorName", info.songAuthor},
                {"_levelAuthorName", info.mapper},
                {"_beatsPerMinute", info.bpm},
                {"_songTimeOffset", info.songTimeOffset},
                {"_shuffle", info.shuffle},
                {"_shufflePeriod", info.shufflePeriod},
                {"_previewStartTime", info.previewStart},
                {"_previewDuration", info.previewDuration},
                {"_songFilename", songFile},
                {"_coverImageFilename", coverFile},
                {"_environmentName", mapEnvironment(info.environment)},
                {"_difficultyBeatmaps", std::move(diffs)}};
}

}  // namespace bscs
