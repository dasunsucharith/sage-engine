#pragma once

// Settings: every player-facing option (graphics, audio, controls, gameplay...) in one typed
// registry, saved to settings.json (ADR 0007, docs/settings_and_input.md).
//
//  * Each setting is DECLARED once with a key ("graphics.fov"), type, default, range or
//    choices, a label and a category. The engine declares its own; games add more from JSON
//    (the "settings" file named in their manifest).
//  * Values are loaded from and saved to settings.json in the player's save folder. Unknown
//    keys are kept (so a mod's settings survive while it is disabled); invalid values fall
//    back to the default with a clear log line.
//  * Command-line flags (--no-vsync, --resolution) become OVERRIDES: they win for this run
//    but are never written to the file, so benchmarks stay reproducible.
//  * Presets (Low/Medium/High/Ultra) are named sets of values. Changing any value that a
//    preset controls switches the preset setting to "custom".
//
// Headless and engine-agnostic: no SDL, no OpenGL (tests/test_settings.cpp).

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace sage {

struct SettingDef {
    enum class Type { Bool, Int, Float, Choice, String };
    std::string key;            // "graphics.fov": the part before the first '.' is the category
    Type type = Type::Bool;
    nlohmann::json defaultValue;
    double minValue = 0.0;      // Int / Float
    double maxValue = 1.0;
    double step = 0.0;          // UI hint for sliders (0 = continuous)
    std::vector<std::string> choices; // Choice
    std::string label;          // Shown in menus: "Field of view"
    std::string description;    // Tooltip / help line
    std::string unit;           // "°", "%", "chunks"...
    bool requiresRestart = false;
    int order = 0;              // Sort order inside its category (declaration order by default)

    std::string category() const { return key.substr(0, key.find('.')); }
};

class Settings {
public:
    using Listener = std::function<void(const std::string& key)>;

    // --- Declaring ---
    // Adds or replaces a definition. Existing values are re-validated against it.
    void declare(SettingDef def);
    // Declares settings (and presets) from JSON text:
    //   { "settings": [ { "key": "...", "type": "float", "default": 1, "min": 0, "max": 2, "label": "..." } ],
    //     "presets":  { "graphics.preset": { "low": { "graphics.shadows": false, ... }, ... } } }
    bool declareFromJson(const std::string& jsonText, const std::string& sourceName, std::string& error);
    bool has(const std::string& key) const { return m_defs.count(key) != 0; }
    const SettingDef* definition(const std::string& key) const;
    // Definitions of a category ("graphics"), sorted for display. Empty category = all.
    std::vector<const SettingDef*> list(const std::string& category = "") const;
    std::vector<std::string> categories() const;

    // --- Reading ---
    nlohmann::json value(const std::string& key) const; // null if undeclared
    bool getBool(const std::string& key, bool fallback = false) const;
    int getInt(const std::string& key, int fallback = 0) const;
    float getFloat(const std::string& key, float fallback = 0.0f) const;
    std::string getString(const std::string& key, const std::string& fallback = "") const;
    bool isOverridden(const std::string& key) const { return m_overrides.count(key) != 0; }

    // --- Writing ---
    // Validates (type, range, choices) and stores the value; returns false with `error` set
    // if it can't be used. Numbers are clamped into range rather than rejected.
    bool set(const std::string& key, const nlohmann::json& value, std::string* error = nullptr);
    void resetToDefault(const std::string& key);
    void resetCategory(const std::string& category); // "" = everything
    // This run only (command-line flags). Never saved; set() on the key removes it.
    void setOverride(const std::string& key, const nlohmann::json& value);

    // --- Presets ---
    // Declares preset `name` of the choice setting `presetKey` ("graphics.preset").
    void definePreset(const std::string& presetKey, const std::string& name, const nlohmann::json& values);
    bool applyPreset(const std::string& presetKey, const std::string& name);

    // --- Extra sections (e.g. "bindings" for the input action map) stored in the same file ---
    nlohmann::json section(const std::string& name) const;
    void setSection(const std::string& name, nlohmann::json data);

    // --- Files ---
    // Missing file = all defaults (not an error). Bad JSON is reported and ignored.
    bool load(const std::filesystem::path& file, std::string* error = nullptr);
    // Writes a temp file then renames it, so a crash never leaves a half-written file.
    bool save(const std::filesystem::path& file, std::string* error = nullptr) const;
    bool dirty() const { return m_dirty; }
    void markSaved() { m_dirty = false; }

    // Called after any value changes (including resets and presets).
    void addListener(Listener listener) { m_listeners.push_back(std::move(listener)); }
    std::uint64_t revision() const { return m_revision; }

private:
    bool validate(const SettingDef& def, const nlohmann::json& in, nlohmann::json& out, std::string& error) const;
    void notify(const std::string& key);
    void markPresetsCustom(const std::string& changedKey);

    std::map<std::string, SettingDef> m_defs;
    std::map<std::string, nlohmann::json> m_values;    // Saved values (only non-defaults are written)
    std::map<std::string, nlohmann::json> m_overrides; // This run only
    nlohmann::json m_unknown = nlohmann::json::object(); // Values for keys nobody declared (kept on save)
    nlohmann::json m_sections = nlohmann::json::object();
    std::map<std::string, std::map<std::string, nlohmann::json>> m_presets; // presetKey -> name -> values
    std::vector<Listener> m_listeners;
    std::uint64_t m_revision = 0;
    int m_nextOrder = 0;
    bool m_dirty = false;
    bool m_applyingPreset = false;
};

// Declares the engine's own settings (graphics, audio, controls, accessibility) and the
// graphics presets. Games add theirs on top. Documented in docs/settings_and_input.md.
void declareEngineSettings(Settings& settings);

} // namespace sage
