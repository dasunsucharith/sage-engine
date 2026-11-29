#include "sage/core/localization.h"

#include "sage/core/settings.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>

namespace fs = std::filesystem;
using nlohmann::json;

namespace sage {

namespace {

// { "menu": { "play": "Play" } } -> "menu.play" = "Play". Returns false on a non-string leaf.
bool flatten(const json& node, const std::string& prefix, std::map<std::string, std::string>& out, std::string& error) {
    for (const auto& [name, value] : node.items()) {
        const std::string key = prefix.empty() ? name : prefix + "." + name;
        if (value.is_object()) {
            if (!flatten(value, key, out, error)) return false;
        } else if (value.is_string()) {
            out[key] = value.get<std::string>();
        } else {
            error = "'" + key + "' must be a string (or an object of strings)";
            return false;
        }
    }
    return true;
}

} // namespace

bool Localization::addJson(const std::string& code, const std::string& text, const std::string& sourceName,
                           std::string& error) {
    const json root = json::parse(text, nullptr, false, true); // Allow comments
    if (root.is_discarded() || !root.is_object()) {
        error = sourceName + ": not a JSON object (check for a missing comma or quote)";
        return false;
    }
    std::map<std::string, std::string> strings;
    if (!flatten(root, "", strings, error)) {
        error = sourceName + ": " + error;
        return false;
    }
    auto& target = m_strings[code];
    for (auto& [key, value] : strings) {
        if (key.rfind("_comment", 0) == 0) continue;
        target[key] = std::move(value);
    }
    ++m_revision;
    return true;
}

fs::file_time_type Localization::folderStamp(const fs::path& folder, std::size_t& files) const {
    fs::file_time_type newest{};
    files = 0;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        if (entry.path().extension() != ".json") continue;
        ++files;
        const auto t = fs::last_write_time(entry.path(), ec);
        if (!ec && t > newest) newest = t;
    }
    return newest;
}

bool Localization::reloadIfChanged() {
    bool changed = false;
    for (const Folder& f : m_folders) {
        std::size_t files = 0;
        const auto stamp = folderStamp(f.path, files);
        if (stamp != f.stamp || files != f.files) {
            changed = true;
            break;
        }
    }
    if (!changed) return false;
    const std::vector<Folder> folders = m_folders;
    const std::string language = m_language;
    clear();
    for (const Folder& f : folders) addFolder(f.path);
    if (m_strings.count(language)) m_language = language;
    std::cout << "[SAGE][Lang] Reloaded translations (" << folders.size() << " folder(s))\n";
    return true;
}

int Localization::addFolder(const fs::path& folder) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return 0;
    Folder record;
    record.path = folder;
    record.stamp = folderStamp(folder, record.files);
    m_folders.push_back(record);
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        if (entry.path().extension() == ".json") files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end()); // Same order on every machine
    int loaded = 0;
    for (const fs::path& file : files) {
        std::ifstream in(file, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string error;
        if (addJson(file.stem().string(), text, file.string(), error)) {
            ++loaded;
        } else {
            std::cerr << "[SAGE][Lang] " << error << " (file skipped)\n";
        }
    }
    return loaded;
}

void Localization::clear() {
    m_strings.clear();
    m_folders.clear();
    ++m_revision;
}

void Localization::setLanguage(const std::string& code) {
    const std::string next = m_strings.count(code) ? code : "en";
    if (code != next) std::cerr << "[SAGE][Lang] No translation files for '" << code << "'; using English\n";
    if (next == m_language) return;
    m_language = next;
    ++m_revision;
}

std::vector<std::string> Localization::languages() const {
    std::vector<std::string> out;
    if (m_strings.count("en")) out.push_back("en");
    for (const auto& [code, strings] : m_strings) {
        if (code != "en" && !strings.empty()) out.push_back(code);
    }
    return out;
}

std::string Localization::languageName(const std::string& code) const {
    const std::string* name = find(code, "_language");
    return name ? *name : code;
}

const std::string* Localization::find(const std::string& code, const std::string& key) const {
    const auto lang = m_strings.find(code);
    if (lang == m_strings.end()) return nullptr;
    const auto it = lang->second.find(key);
    return it == lang->second.end() ? nullptr : &it->second;
}

bool Localization::has(const std::string& key) const {
    return find(m_language, key) || find("en", key);
}

std::string Localization::translate(const std::string& key, const std::string& fallback) const {
    if (const std::string* s = find(m_language, key)) return *s;
    if (const std::string* s = find("en", key)) return *s;
    return fallback.empty() ? key : fallback;
}

std::string Localization::format(const std::string& key, const std::vector<std::string>& args,
                                 const std::string& fallback) const {
    std::string text = translate(key, fallback);
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '{') {
            const std::size_t close = text.find('}', i);
            if (close != std::string::npos && close > i + 1) {
                const std::string digits = text.substr(i + 1, close - i - 1);
                if (std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) {
                    const std::size_t n = static_cast<std::size_t>(std::stoul(digits));
                    if (n >= 1 && n <= args.size()) out += args[n - 1];
                    i = close;
                    continue;
                }
            }
        }
        out.push_back(text[i]);
    }
    return out;
}

std::string Localization::translateText(const std::string& text) const {
    if (text.find("@{") == std::string::npos) return text;
    std::string out;
    out.reserve(text.size());
    std::size_t i = 0;
    while (i < text.size()) {
        const std::size_t at = text.find("@{", i);
        if (at == std::string::npos) break;
        const std::size_t close = text.find('}', at + 2);
        if (close == std::string::npos) break;
        out.append(text, i, at - i);
        out += translate(text.substr(at + 2, close - at - 2));
        i = close + 1;
    }
    out.append(text, i, std::string::npos);
    return out;
}

void declareLanguageSetting(Settings& settings, const Localization& localization) {
    SettingDef d;
    d.key = "accessibility.language";
    d.type = SettingDef::Type::Choice;
    d.choices = localization.languages();
    if (d.choices.empty()) d.choices.push_back("en");
    d.defaultValue = d.choices.front();
    d.label = "Language";
    d.description = "Menus and on-screen text.";
    d.order = 5; // First on the Accessibility tab
    if (const SettingDef* old = settings.definition(d.key); old && old->choices == d.choices) return;
    settings.declare(std::move(d));
}

} // namespace sage
