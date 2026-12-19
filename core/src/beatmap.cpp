#include "bscs/beatmap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "bscs/tempo.hpp"

namespace bscs {
namespace {

using json = nlohmann::json;

// Required numeric field (the time): must exist and be a finite number.
bool getTime(const json& o, const char* key, double& out) {
    if (!o.is_object()) return false;
    auto it = o.find(key);
    if (it == o.end() || !it->is_number()) return false;
    out = it->get<double>();
    return std::isfinite(out);
}

// Optional numeric field: absent -> 0; present but non-numeric/non-finite -> false.
bool getNum(const json& o, const char* key, double& out) {
    out = 0;
    if (!o.is_object()) return false;
    auto it = o.find(key);
    if (it == o.end()) return true;
    if (!it->is_number()) return false;
    out = it->get<double>();
    return std::isfinite(out);
}

// Optional integer field: absent -> 0; must be finite and fit in int32.
bool getInt(const json& o, const char* key, std::int64_t& out) {
    double d;
    if (!getNum(o, key, d)) return false;
    if (d < -2147483648.0 || d > 2147483647.0) return false;
    out = static_cast<std::int64_t>(d);
    return true;
}

bool startsWith(const json& o, const char* key, const char* prefix) {
    if (!o.is_object()) return false;
    auto it = o.find(key);
    if (it == o.end() || !it->is_string()) return false;
    return it->get<std::string>().rfind(prefix, 0) == 0;
}

const json* arrayOf(const json& o, const char* key) {
    if (!o.is_object()) return nullptr;
    auto it = o.find(key);
    return (it != o.end() && it->is_array()) ? &*it : nullptr;
}

// Counts entries of unhandled top-level arrays (skipping "...Data" tables).
void countUnhandled(const json& o, const std::vector<std::string>& handled, size_t& dropped) {
    if (!o.is_object()) return;
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (!it->is_array()) continue;
        const std::string& k = it.key();
        if (std::find(handled.begin(), handled.end(), k) != handled.end()) continue;
        if (k.size() > 4 && k.compare(k.size() - 4, 4, "Data") == 0) continue;
        dropped += it->size();
    }
}

json makeNote(double t, std::int64_t x, std::int64_t y, std::int64_t type, std::int64_t dir) {
    return json{{"_time", t}, {"_lineIndex", x}, {"_lineLayer", y}, {"_type", type},
                {"_cutDirection", dir}};
}

json makeObstacle(double t, std::int64_t x, std::int64_t y, double dur, std::int64_t w) {
    return json{{"_time", t}, {"_lineIndex", x}, {"_type", y <= 1 ? 0 : 1}, {"_duration", dur},
                {"_width", w}};
}

json makeEvent(double t, std::int64_t type, std::int64_t value) {
    return json{{"_time", t}, {"_type", type}, {"_value", value}};
}

struct Out {
    std::vector<json> notes, obstacles, events;
    BeatmapStats stats;
};

void sortByTime(std::vector<json>& v) {
    std::stable_sort(v.begin(), v.end(), [](const json& a, const json& b) {
        return a["_time"].get<double>() < b["_time"].get<double>();
    });
}

json finish(Out& o) {
    sortByTime(o.notes);
    sortByTime(o.obstacles);
    sortByTime(o.events);
    json j;
    j["_version"] = "2.0.0";
    j["_events"] = std::move(o.events);
    j["_notes"] = std::move(o.notes);
    j["_obstacles"] = std::move(o.obstacles);
    return j;
}

// Builds the rescaler; returns false when rescaling is needed but baseBpm is invalid.
bool makeTempo(double baseBpm, std::vector<BpmChange> changes, TempoMap& out, bool& constant) {
    out = TempoMap(baseBpm, std::move(changes));
    constant = out.isConstant();
    return constant || baseBpm > 0;
}

bool convertV2(const json& d, double baseBpm, Out& o) {
    std::vector<BpmChange> changes;
    if (const json* a = arrayOf(d, "_events")) {
        for (const auto& n : *a) {
            double t, fv;
            std::int64_t ty;
            if (getTime(n, "_time", t) && getInt(n, "_type", ty) && ty == 100 &&
                getNum(n, "_floatValue", fv) && fv > 0)
                changes.push_back({t, fv});
        }
    }
    TempoMap tempo(baseBpm, {});
    bool constant = true;
    if (!makeTempo(baseBpm, std::move(changes), tempo, constant)) return false;
    auto conv = [&](double b) { return constant ? b : tempo.toBaseBeats(b); };

    if (const json* a = arrayOf(d, "_notes")) {
        for (const auto& n : *a) {
            double t;
            std::int64_t x, y, ty, cd;
            if (getTime(n, "_time", t) && getInt(n, "_lineIndex", x) && getInt(n, "_lineLayer", y) &&
                getInt(n, "_type", ty) && getInt(n, "_cutDirection", cd)) {
                o.notes.push_back(makeNote(conv(t), x, y, ty, cd));
                (ty == 3 ? o.stats.bombs : o.stats.notes)++;
            } else {
                o.stats.dropped++;
            }
        }
    }
    if (const json* a = arrayOf(d, "_obstacles")) {
        for (const auto& n : *a) {
            double t, dur;
            std::int64_t x, ty, w;
            if (getTime(n, "_time", t) && getInt(n, "_lineIndex", x) && getInt(n, "_type", ty) &&
                getNum(n, "_duration", dur) && getInt(n, "_width", w)) {
                double st = conv(t);
                double len = constant ? dur : conv(t + dur) - st;
                o.obstacles.push_back(json{{"_time", st}, {"_lineIndex", x}, {"_type", ty},
                                           {"_duration", len}, {"_width", w}});
                o.stats.obstacles++;
            } else {
                o.stats.dropped++;
            }
        }
    }
    if (const json* a = arrayOf(d, "_events")) {
        for (const auto& n : *a) {
            double t = 0, fv = 0;
            std::int64_t ty = 0, v = 0;
            if (getTime(n, "_time", t) && getInt(n, "_type", ty) && getInt(n, "_value", v) &&
                ty >= 0 && ty <= 13) {
                o.events.push_back(makeEvent(conv(t), ty, v));
                o.stats.events++;
            } else if (ty == 100 && getNum(n, "_floatValue", fv) && fv > 0) {
                // BPM change: consumed by the tempo map, not emitted
            } else {
                o.stats.dropped++;
            }
        }
    }
    return true;
}

bool convertV3(const json& d, double baseBpm, Out& o) {
    std::vector<BpmChange> changes;
    if (const json* a = arrayOf(d, "bpmEvents")) {
        for (const auto& e : *a) {
            double b, m;
            if (getTime(e, "b", b) && getNum(e, "m", m)) changes.push_back({b, m});
            else o.stats.dropped++;
        }
    }
    TempoMap tempo(baseBpm, {});
    bool constant = true;
    if (!makeTempo(baseBpm, std::move(changes), tempo, constant)) return false;
    auto conv = [&](double b) { return constant ? b : tempo.toBaseBeats(b); };

    if (const json* a = arrayOf(d, "colorNotes")) {
        for (const auto& n : *a) {
            double b;
            std::int64_t x, y, c, dir;
            if (getTime(n, "b", b) && getInt(n, "x", x) && getInt(n, "y", y) && getInt(n, "c", c) &&
                getInt(n, "d", dir)) {
                o.notes.push_back(makeNote(conv(b), x, y, c, dir));
                o.stats.notes++;
            } else {
                o.stats.dropped++;
            }
        }
    }
    if (const json* a = arrayOf(d, "bombNotes")) {
        for (const auto& n : *a) {
            double b;
            std::int64_t x, y;
            if (getTime(n, "b", b) && getInt(n, "x", x) && getInt(n, "y", y)) {
                o.notes.push_back(makeNote(conv(b), x, y, 3, 0));
                o.stats.bombs++;
            } else {
                o.stats.dropped++;
            }
        }
    }
    if (const json* a = arrayOf(d, "obstacles")) {
        for (const auto& n : *a) {
            double b, dur;
            std::int64_t x, y, w;
            if (getTime(n, "b", b) && getInt(n, "x", x) && getInt(n, "y", y) &&
                getNum(n, "d", dur) && getInt(n, "w", w)) {
                double t = conv(b);
                double len = constant ? dur : conv(b + dur) - t;
                o.obstacles.push_back(makeObstacle(t, x, y, len, w));
                o.stats.obstacles++;
            } else {
                o.stats.dropped++;
            }
        }
    }
    if (const json* a = arrayOf(d, "basicBeatmapEvents")) {
        for (const auto& n : *a) {
            double b;
            std::int64_t et, v;
            if (getTime(n, "b", b) && getInt(n, "et", et) && getInt(n, "i", v) && et >= 0 &&
                et <= 13) {
                o.events.push_back(makeEvent(conv(b), et, v));
                o.stats.events++;
            } else {
                o.stats.dropped++;
            }
        }
    }
    countUnhandled(d, {"bpmEvents", "colorNotes", "bombNotes", "obstacles", "basicBeatmapEvents"},
                   o.stats.dropped);
    return true;
}

// Resolves refs[k].i (absent -> 0) into table; nullptr when fractional/out of range.
const json* resolve(const json& ref, const json* table) {
    double i;
    if (!table || !getNum(ref, "i", i) || i < 0 || i != std::floor(i) ||
        i >= static_cast<double>(table->size()))
        return nullptr;
    return &(*table)[static_cast<size_t>(i)];
}

void convertV4(const json& d, const json* lightshow, Out& o) {
    const json* notesData = arrayOf(d, "colorNotesData");
    if (const json* a = arrayOf(d, "colorNotes")) {
        for (const auto& n : *a) {
            double b;
            const json* data = resolve(n, notesData);
            std::int64_t x, y, c, dir;
            if (data && getTime(n, "b", b) && getInt(*data, "x", x) && getInt(*data, "y", y) &&
                getInt(*data, "c", c) && getInt(*data, "d", dir)) {
                o.notes.push_back(makeNote(b, x, y, c, dir));
                o.stats.notes++;
            } else {
                o.stats.dropped++;
            }
        }
    }
    const json* bombData = arrayOf(d, "bombNotesData");
    if (const json* a = arrayOf(d, "bombNotes")) {
        for (const auto& n : *a) {
            double b;
            const json* data = resolve(n, bombData);
            std::int64_t x, y;
            if (data && getTime(n, "b", b) && getInt(*data, "x", x) && getInt(*data, "y", y)) {
                o.notes.push_back(makeNote(b, x, y, 3, 0));
                o.stats.bombs++;
            } else {
                o.stats.dropped++;
            }
        }
    }
    const json* obsData = arrayOf(d, "obstaclesData");
    if (const json* a = arrayOf(d, "obstacles")) {
        for (const auto& n : *a) {
            double b, dur;
            const json* data = resolve(n, obsData);
            std::int64_t x, y, w;
            if (data && getTime(n, "b", b) && getNum(*data, "d", dur) && getInt(*data, "x", x) &&
                getInt(*data, "y", y) && getInt(*data, "w", w)) {
                o.obstacles.push_back(makeObstacle(b, x, y, dur, w));
                o.stats.obstacles++;
            } else {
                o.stats.dropped++;
            }
        }
    }
    countUnhandled(d, {"colorNotes", "bombNotes", "obstacles"}, o.stats.dropped);

    if (lightshow) {
        const json* evData = arrayOf(*lightshow, "basicEventsData");
        if (const json* a = arrayOf(*lightshow, "basicEvents")) {
            for (const auto& n : *a) {
                double b;
                const json* data = resolve(n, evData);
                std::int64_t t, v;
                if (data && getTime(n, "b", b) && getInt(*data, "t", t) && getInt(*data, "i", v) &&
                    t >= 0 && t <= 13) {
                    o.events.push_back(makeEvent(b, t, v));
                    o.stats.events++;
                } else {
                    o.stats.dropped++;
                }
            }
        }
        countUnhandled(*lightshow, {"basicEvents"}, o.stats.dropped);
    }
}

}  // namespace

Expected<ConvertedBeatmap> convertBeatmap(const json& difficulty, const json* lightshow,
                                          double baseBpm) {
    try {
        Out o;
        bool ok = true;
        if (startsWith(difficulty, "_version", "2.")) ok = convertV2(difficulty, baseBpm, o);
        else if (startsWith(difficulty, "version", "3.")) ok = convertV3(difficulty, baseBpm, o);
        else if (startsWith(difficulty, "version", "4.")) convertV4(difficulty, lightshow, o);
        else return Expected<ConvertedBeatmap>::fail(err::kUnsupportedFormat);

        if (!ok) return Expected<ConvertedBeatmap>::fail(err::kUnsupportedFormat);
        ConvertedBeatmap out;
        BeatmapStats st = o.stats;
        out.json = finish(o);
        out.stats = st;
        return Expected<ConvertedBeatmap>::ok(std::move(out));
    } catch (const json::exception&) {
        return Expected<ConvertedBeatmap>::fail(err::kUnsupportedFormat);
    }
}

}  // namespace bscs
