#include "bscs/package.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstddef>
#include <ctime>
#include <map>
#include <memory>
#include <utility>

#include <miniz.h>

#include "bscs/beatmap.hpp"
#include "bscs/fs.hpp"
#include "bscs/info.hpp"

namespace bscs {
namespace {

using json = nlohmann::json;

constexpr uint64_t kMaxUncompressed = 50ull * 1024 * 1024;

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const json* member(const json& o, const char* key) {
    if (!o.is_object()) return nullptr;
    auto it = o.find(key);
    return it == o.end() ? nullptr : &*it;
}

std::string getStr(const json& o, const char* key) {
    const json* v = member(o, key);
    return (v && v->is_string()) ? v->get<std::string>() : std::string();
}

double getNum(const json& o, const char* key) {
    const json* v = member(o, key);
    return (v && v->is_number()) ? v->get<double>() : 0.0;
}

int64_t getInt(const json& o, const char* key) {
    const json* v = member(o, key);
    if (!v || !v->is_number()) return 0;
    if (v->is_number_unsigned()) {
        uint64_t u = v->get<uint64_t>();
        return u > static_cast<uint64_t>(INT64_MAX) ? INT64_MAX : static_cast<int64_t>(u);
    }
    if (v->is_number_integer()) return v->get<int64_t>();
    double d = v->get<double>();
    if (!std::isfinite(d)) return 0;
    if (d >= 9.2e18) return INT64_MAX;
    if (d <= -9.2e18) return INT64_MIN;
    return static_cast<int64_t>(d);
}

// Lowercase extension without dot; "" if none.
std::string extOf(const std::string& name) {
    size_t slash = name.find_last_of("/\\");
    size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    return lower(name.substr(dot + 1));
}

bool simpleExt(const std::string& e) {
    if (e.empty() || e.size() > 8) return false;
    return std::all_of(e.begin(), e.end(),
                       [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; });
}

bool simpleName(const std::string& n) {
    if (n.empty() || n.size() > 64) return false;
    return std::all_of(n.begin(), n.end(),
                       [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; });
}

// Normalised, safe entry name or "" if the path must be rejected.
bool safeEntryName(std::string name, std::string& out) {
    std::replace(name.begin(), name.end(), '\\', '/');
    if (name.empty() || name[0] == '/') return false;
    if (name.size() >= 2 && name[1] == ':') return false;
    size_t start = 0;
    while (start <= name.size()) {
        size_t end = name.find('/', start);
        if (end == std::string::npos) end = name.size();
        if (name.compare(start, end - start, "..") == 0) return false;
        start = end + 1;
    }
    out = std::move(name);
    return true;
}

struct Zip {
    mz_zip_archive z{};
    bool open = false;
    ~Zip() {
        if (open) mz_zip_reader_end(&z);
    }
};

// Extracts one entry fully into memory.
bool extract(Zip& zip, mz_uint index, std::string& out) {
    size_t size = 0;
    void* p = mz_zip_reader_extract_to_heap(&zip.z, index, &size, 0);
    if (!p) return false;
    out.assign(static_cast<const char*>(p), size);
    mz_free(p);
    return true;
}

bool parseJson(std::string s, json& out) {
    size_t skip = (s.size() >= 3 && s.compare(0, 3, "\xEF\xBB\xBF") == 0) ? 3 : 0;
    out = json::parse(s.begin() + static_cast<std::ptrdiff_t>(skip), s.end(), nullptr, false);
    return !out.is_discarded();
}

struct OutFile {
    std::string name, data;
};

Expected<SongMeta> fail(const char* code) { return Expected<SongMeta>::fail(code); }

}  // namespace

bool isValidMapId(std::string_view s) {
    if (s.empty() || s.size() > 16) return false;
    return std::all_of(s.begin(), s.end(),
                       [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; });
}

bool isValidHash(std::string_view s) {
    if (s.empty() || s.size() > 64) return false;
    return std::all_of(s.begin(), s.end(),
                       [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

json toJson(const SongMeta& m) {
    json j = json{{"id", m.id},
                {"hash", m.hash},
                {"songName", m.songName},
                {"songSubName", m.songSubName},
                {"songAuthor", m.songAuthor},
                {"mapper", m.mapper},
                {"coverFile", m.coverFile},
                {"bpm", m.bpm},
                {"durationSec", m.durationSec},
                {"difficulties", m.difficulties},
                {"installedAt", m.installedAt},
                {"sizeBytes", m.sizeBytes}};
    if (m.own) j["own"] = true;
    return j;
}

std::optional<SongMeta> songMetaFromJson(const json& j) {
    if (!j.is_object()) return std::nullopt;
    SongMeta m;
    m.id = getStr(j, "id");
    m.hash = getStr(j, "hash");
    if (!isValidMapId(m.id) || !isValidHash(m.hash)) return std::nullopt;
    m.songName = getStr(j, "songName");
    m.songSubName = getStr(j, "songSubName");
    m.songAuthor = getStr(j, "songAuthor");
    m.mapper = getStr(j, "mapper");
    m.coverFile = getStr(j, "coverFile");
    m.bpm = getNum(j, "bpm");
    m.durationSec = static_cast<int>(getInt(j, "durationSec"));
    m.installedAt = getInt(j, "installedAt");
    m.sizeBytes = static_cast<uint64_t>(std::max<int64_t>(0, getInt(j, "sizeBytes")));
    if (const json* o = member(j, "own")) m.own = o->is_boolean() && o->get<bool>();
    if (const json* d = member(j, "difficulties"); d && d->is_array())
        for (const auto& e : *d)
            if (e.is_string()) m.difficulties.push_back(e.get<std::string>());
    return m;
}

// File name that is safe to create as-is inside a song folder (raw installs).
bool plainFileName(const std::string& n) {
    if (n.empty() || n.size() > 128 || n[0] == '.' || n == kMetaFile) return false;
    return std::all_of(n.begin(), n.end(), [](char c) {
        unsigned char u = static_cast<unsigned char>(c);
        return u >= 0x20 && u != 0x7F && c != '/' && c != '\\' && c != ':' && c != '*' && c != '?' &&
               c != '"' && c != '<' && c != '>' && c != '|';
    });
}

Expected<SongMeta> installPackage(std::string_view zipBytes, const SongMeta& source,
                                  const std::string& root, InstallMode mode) {
    if (!isValidMapId(source.id) || !isValidHash(source.hash)) return fail(err::kZipInvalid);

    // ---- Stage 1: everything in memory, filesystem untouched. ----
    Zip zip;
    if (!mz_zip_reader_init_mem(&zip.z, zipBytes.data(), zipBytes.size(), 0))
        return fail(err::kZipInvalid);
    zip.open = true;

    std::map<std::string, mz_uint> entries;  // lowercase normalised name -> index
    uint64_t total = 0;
    mz_uint count = mz_zip_reader_get_num_files(&zip.z);
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip.z, i, &st)) return fail(err::kZipInvalid);
        // Raw name length vs. NUL-terminated copy: embedded NUL or truncation -> reject.
        if (mz_zip_reader_get_filename(&zip.z, i, nullptr, 0) - 1 != std::strlen(st.m_filename))
            return fail(err::kZipInvalid);
        std::string name;
        if (!safeEntryName(st.m_filename, name)) return fail(err::kZipInvalid);
        if (mz_zip_reader_is_file_a_directory(&zip.z, i) || name.back() == '/') continue;
        // Crafted zip64 headers can claim data that is not there.
        if ((st.m_uncomp_size != 0 && st.m_comp_size == 0) || st.m_comp_size > zipBytes.size())
            return fail(err::kZipInvalid);
        if (st.m_uncomp_size > kMaxUncompressed - total) return fail(err::kZipInvalid);
        total += st.m_uncomp_size;
        entries.emplace(lower(name), i);
    }

    // Info.dat at the root or inside exactly one top-level folder.
    std::string prefix;
    auto infoIt = entries.find("info.dat");
    if (infoIt == entries.end()) {
        infoIt = entries.end();
        int found = 0;
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            const std::string& n = it->first;
            size_t slash = n.find('/');
            if (slash == std::string::npos || n.substr(slash + 1) != "info.dat") continue;
            infoIt = it;
            prefix = n.substr(0, slash + 1);
            ++found;
        }
        if (found != 1) return fail(err::kZipInvalid);
    }

    auto readEntry = [&](const std::string& rel, std::string& out) {
        std::string n = rel;
        std::replace(n.begin(), n.end(), '\\', '/');
        auto it = entries.find(prefix + lower(n));
        return it != entries.end() && extract(zip, it->second, out);
    };

    std::string text;
    json infoJson;
    if (!extract(zip, infoIt->second, text) || !parseJson(std::move(text), infoJson))
        return fail(err::kZipInvalid);

    json audioData;
    const json* audioPtr = nullptr;
    if (const json* audio = member(infoJson, "audio")) {
        std::string fn = getStr(*audio, "audioDataFilename");
        if (!fn.empty()) {
            if (!readEntry(fn, text) || !parseJson(std::move(text), audioData))
                return fail(err::kUnsupportedFormat);
            audioPtr = &audioData;
        }
    }

    auto parsed = parseInfo(infoJson, audioPtr);
    if (!parsed) return fail(parsed.error.c_str());
    const ParsedInfo& info = *parsed.value;

    std::vector<OutFile> files;
    SongMeta meta;
    std::string coverName;

    if (mode == InstallMode::Raw) {
        // Copy every file next to Info.dat under its original name.
        bool haveAudio = false;
        const std::string audioKey = prefix + lower(info.songFile);
        const std::string coverKey = info.coverFile.empty() ? "" : prefix + lower(info.coverFile);
        for (const auto& [key, index] : entries) {
            if (key.compare(0, prefix.size(), prefix) != 0) continue;
            if (key.find('/', prefix.size()) != std::string::npos) continue;
            mz_zip_archive_file_stat st;
            if (!mz_zip_reader_file_stat(&zip.z, index, &st)) return fail(err::kZipInvalid);
            std::string full;
            if (!safeEntryName(st.m_filename, full)) return fail(err::kZipInvalid);
            std::string name = full.substr(prefix.size());
            if (!plainFileName(name)) continue;
            std::string data;
            if (!extract(zip, index, data)) return fail(err::kZipInvalid);
            if (key == audioKey) haveAudio = true;
            if (key == coverKey) coverName = name;
            files.push_back({std::move(name), std::move(data)});
        }
        if (!haveAudio) return fail(err::kUnsupportedFormat);
        for (const auto& d : info.standard) meta.difficulties.push_back(d.difficulty);
    } else {
    // Audio.
    std::string audioExt = extOf(info.songFile);
    std::string songName;
    if (audioExt == "egg" || audioExt == "ogg")
        songName = "song.ogg";
    else if (audioExt == "wav")
        songName = "song.wav";
    else
        return fail(err::kUnsupportedFormat);
    {
        std::string audio;
        if (!readEntry(info.songFile, audio)) return fail(err::kUnsupportedFormat);
        files.push_back({songName, std::move(audio)});
    }

    // Cover (optional).
    if (!info.coverFile.empty()) {
        std::string ext = extOf(info.coverFile), cover;
        if (simpleExt(ext) && readEntry(info.coverFile, cover)) {
            coverName = "cover." + ext;
            files.push_back({coverName, std::move(cover)});
        }
    }

    // Difficulties.
    for (const auto& d : info.standard) {
        if (!simpleName(d.difficulty)) return fail(err::kUnsupportedFormat);
        json beatmap, lightshow;
        if (!readEntry(d.beatmapFile, text) || !parseJson(std::move(text), beatmap))
            return fail(err::kUnsupportedFormat);
        const json* lsPtr = nullptr;
        if (!d.lightshowFile.empty()) {
            if (!readEntry(d.lightshowFile, text) || !parseJson(std::move(text), lightshow))
                return fail(err::kUnsupportedFormat);
            lsPtr = &lightshow;
        }
        auto conv = convertBeatmap(beatmap, lsPtr, info.bpm);
        if (!conv) return fail(conv.error.c_str());
        files.push_back({d.difficulty + ".dat", conv.value->json.dump()});
        meta.difficulties.push_back(d.difficulty);
    }

    files.push_back({"Info.dat", toGameInfo(info, songName, coverName).dump()});
    }  // InstallMode::Convert

    meta.id = source.id;
    meta.hash = source.hash;
    meta.durationSec = source.durationSec;
    meta.own = source.own;
    meta.songName = info.songName;
    meta.songSubName = info.songSubName;
    meta.songAuthor = info.songAuthor;
    meta.mapper = info.mapper;
    meta.bpm = info.bpm;
    meta.coverFile = coverName;
    meta.installedAt = static_cast<int64_t>(std::time(nullptr));

    // ---- Stage 2: write to tmp, then swap into CustomLevels. ----
    const std::string tmpDir = fs::join(root, "tmp");
    const std::string levels = fs::join(root, "CustomLevels");
    const std::string work = fs::join(tmpDir, source.id + "-" + source.hash);
    const std::string old = fs::join(tmpDir, source.id + ".old");
    const std::string dest = fs::join(levels, source.id);

    auto failDisk = [&]() {
        fs::removeAll(work);
        return fail(err::kDiskWriteFailed);
    };

    if (!fs::makeDirs(tmpDir) || !fs::makeDirs(levels)) return fail(err::kDiskWriteFailed);
    // Recover from a crashed earlier swap: restore a stale .old, or drop it.
    if (fs::isDir(old)) {
        if (!fs::exists(dest)) {
            if (!fs::rename(old, dest)) return fail(err::kDiskWriteFailed);
        } else {
            fs::removeAll(old);
        }
    }
    fs::removeAll(work);
    if (!fs::makeDirs(work)) return failDisk();
    for (const auto& f : files)
        if (!fs::writeFile(fs::join(work, f.name), f.data)) return failDisk();

    // sizeBytes covers everything except bscs.json itself.
    meta.sizeBytes = fs::treeSize(work);
    if (!fs::writeFile(fs::join(work, kMetaFile), toJson(meta).dump())) return failDisk();

    bool hadOld = fs::exists(dest);
    if (hadOld) {
        fs::removeAll(old);
        if (!fs::rename(dest, old)) return failDisk();
    }
    if (!fs::rename(work, dest)) {
        if (hadOld && !fs::rename(old, dest)) {
            // Rollback failed: leave .old in place; the next install restores it.
        }
        return failDisk();
    }
    if (hadOld) fs::removeAll(old);
    return Expected<SongMeta>::ok(std::move(meta));
}

}  // namespace bscs
