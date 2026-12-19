#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace bscs {

// GoldHEN's plugins.ini lists, under a `[TITLE_ID]` header, the plugin files loaded into that title.
// Returns `ini` with `pluginPath` listed under `[section]`. Text that already lists it comes back
// unchanged; a missing section is appended. Every other line and the line endings are kept.
std::string addPluginEntry(std::string_view ini, std::string_view section, std::string_view pluginPath);

struct PluginInstall {
    bool ok = false;
    bool pluginCopied = false;  // the plugin file was written (new or different from the packaged one)
    bool iniChanged = false;    // plugins.ini was written
    std::string error;          // set when ok is false
};

// Copies the plugin file `source` to `goldhenDir`/plugins/`fileName` when that file is missing or
// differs, and lists it in `goldhenDir`/plugins.ini under every title in `titleIds`. Before the first
// change of an existing plugins.ini a copy is kept as plugins.ini.bak. Nothing else is touched.
PluginInstall installPlugin(const std::string& source, const std::string& goldhenDir, const std::string& fileName,
                            const std::vector<std::string>& titleIds);

}  // namespace bscs
