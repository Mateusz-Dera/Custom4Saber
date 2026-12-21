#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "bscs/common.hpp"
#include "bscs/package.hpp"

namespace bscs {

// One song the user put into an import folder: a folder with Info.dat, or a .zip file.
struct ImportItem {
    std::string path;  // absolute path of the folder or the zip file
    std::string name;  // folder name, or file name without ".zip"
    bool zip = false;
};

// Largest song an import reads (the whole song is held in memory while it is installed).
inline constexpr uint64_t kMaxImportBytes = 256ull * 1024 * 1024;

// Songs directly inside `dir`, sorted by name. A missing folder gives an empty list.
std::vector<ImportItem> listImports(const std::string& dir);

// Id of the installed song for an import item: "own" and 13 hexadecimal digits made from the
// lower-case item name. The same item always gets the same id, so a second import replaces the first.
std::string importId(const std::string& name);

// Installs the item unchanged (InstallMode::Raw) as `<root>/CustomLevels/<importId>` and marks it as
// the user's own song (SongMeta::own). The files are untrusted and go through the same checks as a
// downloaded zip. Callers must serialize it with installPackage and song deletion for the same root.
Expected<SongMeta> importSong(const ImportItem& item, const std::string& root);

// The two halves of importSong, for a caller that can read the import folder only for a short time:
// readImport gives the item as zip bytes, installImport installs those bytes under the item's name.
Expected<std::string> readImport(const ImportItem& item);
Expected<SongMeta> installImport(const std::string& name, std::string_view zipBytes, const std::string& root);

}  // namespace bscs
