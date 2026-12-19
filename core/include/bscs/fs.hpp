#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bscs::fs {

std::string join(std::string_view a, std::string_view b);
bool exists(const std::string& p);
bool isDir(const std::string& p);
// Entry names without "." and "..", sorted.
std::vector<std::string> listDir(const std::string& p);
std::optional<std::string> readFile(const std::string& p);
// Writes to p + ".part", fsyncs, then renames over p.
bool writeFile(const std::string& p, std::string_view data);
// Like mkdir -p.
bool makeDirs(const std::string& p);
bool removeAll(const std::string& p);
bool rename(const std::string& from, const std::string& to);
// Sum of regular file sizes under p (p itself may be a file).
uint64_t treeSize(const std::string& p);
// Creates a unique directory parent/prefixXXXXXX; returns "" on failure.
std::string makeTempDir(const std::string& parent, std::string_view prefix);

}  // namespace bscs::fs
