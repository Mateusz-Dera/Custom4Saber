#pragma once
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "bscs/assets.hpp"

namespace bscs {

// UI texts from the lang/<code>.json files (one flat JSON object of key -> text per language).
// English is the reference: a key missing from the chosen language falls back to English, then to the key.
class Translations {
public:
    // Reads every "lang/<code>.json" asset. Files that are not a JSON object of strings are skipped.
    explicit Translations(const std::vector<Asset>& assets);

    // Language codes that were loaded, sorted (e.g. "en", "pl", "pt-BR").
    std::vector<std::string> languages() const;

    // Picks `code`, else its base language ("pt-BR" -> "pt"), else English. Returns the code in use.
    const std::string& select(std::string_view code);
    const std::string& language() const { return current_; }

    // Text for `key` in the selected language. The reference stays valid for the object's lifetime.
    const std::string& text(std::string_view key) const;

    // text(key) with every "{name}" replaced by the matching value.
    std::string format(std::string_view key,
                       const std::vector<std::pair<std::string_view, std::string>>& params) const;

private:
    using Table = std::map<std::string, std::string, std::less<>>;
    std::map<std::string, Table, std::less<>> tables_;
    mutable std::map<std::string, std::string, std::less<>> missing_;  // keys returned as themselves
    std::string current_ = "en";
};

}  // namespace bscs
