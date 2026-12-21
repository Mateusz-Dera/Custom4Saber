#include "bscs/import.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include <miniz.h>

#include "bscs/fs.hpp"

namespace bscs {
namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool endsWith(const std::string& s, const char* suffix) {
    const std::string t = suffix;
    return s.size() > t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}

uint64_t fnv1a(std::string_view data) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : data) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

std::string hex(uint64_t v, int digits) {
    char b[24];
    std::snprintf(b, sizeof(b), "%016llx", static_cast<unsigned long long>(v));
    return std::string(b + 16 - digits, static_cast<size_t>(digits));
}

// Name of the Info.dat of a song folder as it is spelled on disk, or "".
std::string infoFileOf(const std::string& dir) {
    for (const std::string& n : fs::listDir(dir))
        if (lower(n) == "info.dat" && !fs::isDir(fs::join(dir, n))) return n;
    return "";
}

// The files directly inside `dir` as a zip archive without compression. False when a file cannot be
// read or the folder is larger than the limit.
bool zipFolder(const std::string& dir, std::string& out) {
    mz_zip_archive z{};
    if (!mz_zip_writer_init_heap(&z, 0, 0)) return false;
    bool ok = true;
    uint64_t total = 0;
    for (const std::string& n : fs::listDir(dir)) {
        const std::string p = fs::join(dir, n);
        if (fs::isDir(p)) continue;
        total += fs::treeSize(p);
        if (total > kMaxImportBytes) { ok = false; break; }
        auto data = fs::readFile(p);
        if (!data || !mz_zip_writer_add_mem(&z, n.c_str(), data->data(), data->size(), MZ_NO_COMPRESSION)) {
            ok = false;
            break;
        }
    }
    void* buf = nullptr;
    size_t size = 0;
    ok = ok && mz_zip_writer_finalize_heap_archive(&z, &buf, &size);
    if (ok) out.assign(static_cast<const char*>(buf), size);
    mz_zip_writer_end(&z);
    if (buf) mz_free(buf);
    return ok;
}

}  // namespace

std::vector<ImportItem> listImports(const std::string& dir) {
    std::vector<ImportItem> out;
    if (!fs::isDir(dir)) return out;
    for (const std::string& n : fs::listDir(dir)) {
        if (n.empty() || n[0] == '.') continue;
        const std::string p = fs::join(dir, n);
        if (fs::isDir(p)) {
            if (!infoFileOf(p).empty()) out.push_back({p, n, false});
        } else if (endsWith(lower(n), ".zip")) {
            out.push_back({p, n.substr(0, n.size() - 4), true});
        }
    }
    return out;
}

std::string importId(const std::string& name) { return "own" + hex(fnv1a(lower(name)), 13); }

Expected<std::string> readImport(const ImportItem& item) {
    std::string zip;
    if (item.zip) {
        if (fs::treeSize(item.path) > kMaxImportBytes) return Expected<std::string>::fail(err::kZipInvalid);
        auto data = fs::readFile(item.path);
        if (!data) return Expected<std::string>::fail(err::kNotFound);
        zip = std::move(*data);
    } else if (!zipFolder(item.path, zip)) {
        return Expected<std::string>::fail(err::kZipInvalid);
    }
    return Expected<std::string>::ok(std::move(zip));
}

Expected<SongMeta> installImport(const std::string& name, std::string_view zipBytes, const std::string& root) {
    SongMeta source;
    source.id = importId(name);
    source.hash = hex(fnv1a(zipBytes), 16);
    source.own = true;
    return installPackage(zipBytes, source, root, InstallMode::Raw);
}

Expected<SongMeta> importSong(const ImportItem& item, const std::string& root) {
    auto zip = readImport(item);
    if (!zip) return Expected<SongMeta>::fail(zip.error);
    return installImport(item.name, *zip.value, root);
}

}  // namespace bscs
