#include "bscs/i18n.hpp"

#include <nlohmann/json.hpp>

namespace bscs {

Translations::Translations(const std::vector<Asset>& assets) {
    constexpr std::string_view prefix = "lang/", suffix = ".json";
    for (const Asset& a : assets) {
        if (a.path.size() <= prefix.size() + suffix.size()) continue;
        if (a.path.substr(0, prefix.size()) != prefix) continue;
        if (a.path.substr(a.path.size() - suffix.size()) != suffix) continue;
        auto j = nlohmann::json::parse(a.data, nullptr, false);
        if (!j.is_object()) continue;
        Table table;
        for (auto it = j.begin(); it != j.end(); ++it)
            if (it.value().is_string()) table[it.key()] = it.value().get<std::string>();
        std::string code(a.path.substr(prefix.size(), a.path.size() - prefix.size() - suffix.size()));
        tables_[std::move(code)] = std::move(table);
    }
}

std::vector<std::string> Translations::languages() const {
    std::vector<std::string> out;
    for (const auto& [code, table] : tables_) out.push_back(code);
    return out;
}

const std::string& Translations::select(std::string_view code) {
    if (tables_.find(code) != tables_.end()) {
        current_ = std::string(code);
    } else {
        std::string_view base = code.substr(0, code.find('-'));
        current_ = tables_.find(base) != tables_.end() ? std::string(base) : "en";
    }
    return current_;
}

const std::string& Translations::text(std::string_view key) const {
    for (std::string_view code : {std::string_view(current_), std::string_view("en")}) {
        auto t = tables_.find(code);
        if (t == tables_.end()) continue;
        auto e = t->second.find(key);
        if (e != t->second.end()) return e->second;
    }
    auto m = missing_.find(key);
    if (m == missing_.end()) m = missing_.emplace(std::string(key), std::string(key)).first;
    return m->second;
}

std::string Translations::format(std::string_view key,
                                 const std::vector<std::pair<std::string_view, std::string>>& params) const {
    std::string s = text(key);
    for (const auto& [name, value] : params) {
        const std::string token = "{" + std::string(name) + "}";
        for (size_t at = s.find(token); at != std::string::npos; at = s.find(token, at + value.size()))
            s.replace(at, token.size(), value);
    }
    return s;
}

}  // namespace bscs
