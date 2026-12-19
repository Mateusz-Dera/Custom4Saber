#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "bscs/package.hpp"

namespace bscs {

// Installed songs under `<root>/CustomLevels/<id>/` (each with bscs.json).
// Not internally synchronized: callers must serialize remove() with installPackage
// for the same root.
class SongLibrary {
public:
    explicit SongLibrary(std::string root);

    // Newest installedAt first, ties by id ascending. Folders without a valid
    // bscs.json, or whose name differs from the id inside it, are skipped.
    std::vector<SongMeta> list() const;
    // Only ids matching isValidMapId are accepted.
    std::optional<SongMeta> find(const std::string& id) const;
    // False for an invalid id or a missing folder. The folder is first renamed to
    // `<root>/tmp/<id>.del-XXXXXX` (so the game never sees a half-deleted level) and then
    // deleted; it is deleted in place only if that rename is impossible.
    bool remove(const std::string& id);
    // Sum of sizeBytes over list().
    uint64_t totalSize() const;
    // Absolute path of the cover image, or "" when absent/unsafe.
    std::string coverPath(const std::string& id) const;

private:
    std::string songsDir() const;
    std::string root_;
};

}  // namespace bscs
