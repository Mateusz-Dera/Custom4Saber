#include "bscs/library.hpp"

#include <algorithm>
#include <utility>

#include "bscs/fs.hpp"

namespace bscs {

SongLibrary::SongLibrary(std::string root) : root_(std::move(root)) {}

std::string SongLibrary::songsDir() const { return fs::join(root_, "CustomLevels"); }

std::optional<SongMeta> SongLibrary::find(const std::string& id) const {
    if (!isValidMapId(id)) return std::nullopt;
    auto text = fs::readFile(fs::join(fs::join(songsDir(), id), kMetaFile));
    if (!text) return std::nullopt;
    auto j = nlohmann::json::parse(*text, nullptr, false);
    if (j.is_discarded()) return std::nullopt;
    auto m = songMetaFromJson(j);
    if (!m || m->id != id) return std::nullopt;
    if (m->sizeBytes == 0) {
        // Songs installed by an older version have no stored size: measure the folder, without bscs.json.
        const std::string dir = fs::join(songsDir(), id);
        const uint64_t all = fs::treeSize(dir), meta = fs::treeSize(fs::join(dir, kMetaFile));
        m->sizeBytes = all > meta ? all - meta : 0;
    }
    return m;
}

std::vector<SongMeta> SongLibrary::list() const {
    std::vector<SongMeta> out;
    if (!fs::isDir(songsDir())) return out;
    for (const auto& name : fs::listDir(songsDir())) {
        if (auto m = find(name)) out.push_back(std::move(*m));
    }
    std::sort(out.begin(), out.end(), [](const SongMeta& a, const SongMeta& b) {
        if (a.installedAt != b.installedAt) return a.installedAt > b.installedAt;
        return a.id < b.id;
    });
    return out;
}

bool SongLibrary::remove(const std::string& id) {
    if (!isValidMapId(id)) return false;
    const std::string dir = fs::join(songsDir(), id);
    if (!fs::isDir(dir)) return false;
    // Move the folder out of CustomLevels in one rename, so the game never lists a
    // half-deleted level, then delete it from tmp. The unique empty directory made by
    // makeTempDir is replaced by the rename.
    const std::string tmpDir = fs::join(root_, "tmp");
    std::string trash;
    if (fs::makeDirs(tmpDir)) trash = fs::makeTempDir(tmpDir, id + ".del-");
    if (trash.empty() || !fs::rename(dir, trash)) {
        if (!trash.empty()) fs::removeAll(trash);
        return fs::removeAll(dir);  // cannot move (e.g. tmp not writable): delete in place
    }
    // Also drop leftovers of deletions interrupted earlier (only remove() makes these).
    for (const auto& name : fs::listDir(tmpDir))
        if (name.find(".del-") != std::string::npos) fs::removeAll(fs::join(tmpDir, name));
    return true;
}

uint64_t SongLibrary::totalSize() const {
    uint64_t sum = 0;
    for (const auto& m : list()) sum += m.sizeBytes;
    return sum;
}

std::string SongLibrary::coverPath(const std::string& id) const {
    auto m = find(id);
    if (!m || m->coverFile.empty() || m->coverFile.find('/') != std::string::npos ||
        m->coverFile == "." || m->coverFile == "..")
        return "";
    std::string p = fs::join(fs::join(songsDir(), id), m->coverFile);
    return fs::exists(p) ? p : "";
}

}  // namespace bscs
