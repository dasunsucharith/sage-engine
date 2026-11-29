#pragma once

// Localization: translated text for menus, HUDs and settings (ADR 0008, docs/translations.md).
//
//  * Strings live in plain JSON files, one per language, named by its code: lang/en.json,
//    lang/es.json... The engine's own strings are in assets/lang/; a resource adds its
//    own with "lang": "lang" in its manifest. Later folders win, so a game can reword an
//    engine string.
//  * Files may nest objects; keys are joined with dots:
//        { "_language": "Español", "menu": { "play": "Jugar" } }   ->   menu.play
//    "_language" is the name shown in the language list (in that language).
//  * Lookups fall back: current language -> English ("en") -> the caller's fallback -> the
//    key itself, so a missing translation shows English, never a blank button.
//  * Placeholders: "{1} chunks ready" with format(key, {"12"}). Named ones are not needed
//    yet; order differs between languages, so always number them.
//  * In RML files, write @{menu.play} anywhere in text and it is translated when the
//    document loads (documents reload when the language changes).
//
// Headless (tests/test_localization.cpp).

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace sage {

class Settings;

class Localization {
public:
    // Loads every <code>.json in `folder`. Missing folder = nothing (not an error).
    // Returns the number of files loaded; bad files are logged with their path and skipped.
    int addFolder(const std::filesystem::path& folder);
    // Adds strings for one language from JSON text. Returns false with `error` set if the
    // text isn't a JSON object of strings / nested objects.
    bool addJson(const std::string& languageCode, const std::string& jsonText, const std::string& sourceName,
                 std::string& error);
    void clear(); // Forgets strings and folders

    // Hot reload: true (and every folder loaded again, in the same order) if a .json file in
    // a loaded folder was saved, added or removed since it was loaded. Cheap enough to call
    // twice a second.
    bool reloadIfChanged();

    // Unknown codes fall back to English (and are reported by language()).
    void setLanguage(const std::string& code);
    const std::string& language() const { return m_language; }
    // Codes of every language with at least one string, sorted, "en" first.
    std::vector<std::string> languages() const;
    // The "_language" name of a language ("Español"), else its code.
    std::string languageName(const std::string& code) const;

    bool has(const std::string& key) const;
    // Current language -> English -> fallback (if not empty) -> key.
    std::string translate(const std::string& key, const std::string& fallback = "") const;
    // translate() then replaces {1}, {2}... with args.
    std::string format(const std::string& key, const std::vector<std::string>& args,
                       const std::string& fallback = "") const;
    // Replaces every @{key} in `text` (used for RML documents). Unknown keys stay readable:
    // @{menu.play} becomes "menu.play".
    std::string translateText(const std::string& text) const;

    // Bumped whenever strings or the language change (menus rebuild their text).
    std::uint64_t revision() const { return m_revision; }

private:
    const std::string* find(const std::string& code, const std::string& key) const;

    std::filesystem::file_time_type folderStamp(const std::filesystem::path& folder, std::size_t& files) const;

    std::map<std::string, std::map<std::string, std::string>> m_strings; // code -> key -> text
    struct Folder {
        std::filesystem::path path;
        std::filesystem::file_time_type stamp{}; // Newest .json write time when loaded
        std::size_t files = 0;
    };
    std::vector<Folder> m_folders;
    std::string m_language = "en";
    std::uint64_t m_revision = 0;
};

// Declares (or re-declares, when a game adds languages) the accessibility.language choice
// setting with every language that has strings. A saved choice of a language that isn't
// loaded yet is kept until it is (see Settings::declare).
void declareLanguageSetting(Settings& settings, const Localization& localization);

} // namespace sage
