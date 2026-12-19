#include "bscs/plugin_install.hpp"

#include "bscs/fs.hpp"

namespace bscs {

namespace {

std::string_view trim(std::string_view s) {
    const char* ws = " \t\r\n";
    size_t a = s.find_first_not_of(ws);
    if (a == std::string_view::npos) return {};
    size_t b = s.find_last_not_of(ws);
    return s.substr(a, b - a + 1);
}

struct Line {
    size_t begin, end;  // [begin, end) with the line ending
};

std::vector<Line> splitLines(std::string_view s) {
    std::vector<Line> out;
    for (size_t at = 0; at < s.size();) {
        size_t nl = s.find('\n', at);
        size_t end = nl == std::string_view::npos ? s.size() : nl + 1;
        out.push_back({at, end});
        at = end;
    }
    return out;
}

bool isHeader(std::string_view line) {
    line = trim(line);
    return line.size() >= 2 && line.front() == '[' && line.back() == ']';
}

}  // namespace

std::string addPluginEntry(std::string_view ini, std::string_view section, std::string_view pluginPath) {
    const std::string eol = ini.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
    const std::string header = "[" + std::string(section) + "]";
    const std::vector<Line> lines = splitLines(ini);

    size_t first = lines.size();
    for (size_t i = 0; i < lines.size(); ++i) {
        if (trim(ini.substr(lines[i].begin, lines[i].end - lines[i].begin)) == header) {
            first = i;
            break;
        }
    }

    if (first == lines.size()) {  // no such section: append one
        std::string out(ini);
        if (!out.empty() && out.back() != '\n') out += eol;
        if (!out.empty()) out += eol;
        out += header + eol + std::string(pluginPath) + eol;
        return out;
    }

    size_t insertAfter = first;  // last line of the section that has text
    for (size_t i = first + 1; i < lines.size(); ++i) {
        std::string_view line = ini.substr(lines[i].begin, lines[i].end - lines[i].begin);
        if (isHeader(line)) break;
        std::string_view t = trim(line);
        if (t == pluginPath) return std::string(ini);
        if (!t.empty()) insertAfter = i;
    }

    std::string out(ini.substr(0, lines[insertAfter].end));
    if (out.back() != '\n') out += eol;
    out += std::string(pluginPath) + eol;
    out += ini.substr(lines[insertAfter].end);
    return out;
}

PluginInstall installPlugin(const std::string& source, const std::string& goldhenDir, const std::string& fileName,
                            const std::vector<std::string>& titleIds) {
    PluginInstall r;
    const auto packaged = fs::readFile(source);
    if (!packaged || packaged->empty()) {
        r.error = "cannot read " + source;
        return r;
    }
    const std::string pluginsDir = fs::join(goldhenDir, "plugins");
    const std::string target = fs::join(pluginsDir, fileName);
    if (!fs::makeDirs(pluginsDir)) {
        r.error = "cannot create " + pluginsDir;
        return r;
    }
    const auto installed = fs::readFile(target);
    if (!installed || *installed != *packaged) {
        if (!fs::writeFile(target, *packaged)) {
            r.error = "cannot write " + target;
            return r;
        }
        r.pluginCopied = true;
    }

    const std::string iniPath = fs::join(goldhenDir, "plugins.ini");
    const auto before = fs::readFile(iniPath);
    std::string after = before.value_or("");
    for (const std::string& id : titleIds) after = addPluginEntry(after, id, target);
    if (!before || after != *before) {
        const std::string backup = iniPath + ".bak";
        if (before && !fs::exists(backup) && !fs::writeFile(backup, *before)) {
            r.error = "cannot write " + backup;
            return r;
        }
        if (!fs::writeFile(iniPath, after)) {
            r.error = "cannot write " + iniPath;
            return r;
        }
        r.iniChanged = true;
    }
    r.ok = true;
    return r;
}

}  // namespace bscs
