#include "sage/core/settings.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>

namespace sage {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

const char* typeName(SettingDef::Type t) {
    switch (t) {
    case SettingDef::Type::Bool: return "bool";
    case SettingDef::Type::Int: return "int";
    case SettingDef::Type::Float: return "float";
    case SettingDef::Type::Choice: return "choice";
    case SettingDef::Type::String: return "string";
    }
    return "?";
}

bool parseType(const std::string& s, SettingDef::Type& out) {
    if (s == "bool") out = SettingDef::Type::Bool;
    else if (s == "int") out = SettingDef::Type::Int;
    else if (s == "float") out = SettingDef::Type::Float;
    else if (s == "choice") out = SettingDef::Type::Choice;
    else if (s == "string") out = SettingDef::Type::String;
    else return false;
    return true;
}

} // namespace

// ---------------------------------------------------------------------------------------
// Declaring
// ---------------------------------------------------------------------------------------

void Settings::declare(SettingDef def) {
    if (def.order == 0) def.order = (++m_nextOrder) * 10; // Gaps let later settings slot in between
    std::string error;
    json normalized;
    if (!validate(def, def.defaultValue, normalized, error)) {
        std::cerr << "[SAGE][Settings] Default for '" << def.key << "' is invalid (" << error << ")\n";
        normalized = def.type == SettingDef::Type::Bool ? json(false)
                   : def.type == SettingDef::Type::Choice && !def.choices.empty() ? json(def.choices.front())
                   : def.type == SettingDef::Type::String ? json("") : json(def.minValue);
    }
    def.defaultValue = normalized;
    const std::string key = def.key;
    m_defs[key] = std::move(def);
    // A value loaded before the setting was declared (games declare after the file loads).
    // A value that doesn't fit is KEPT aside (and still saved): the setting may be declared
    // again with more choices, e.g. a language that a game adds after the engine declared
    // accessibility.language.
    if (m_unknown.contains(key)) {
        json ok;
        if (validate(m_defs[key], m_unknown[key], ok, error)) {
            m_values[key] = ok;
            m_unknown.erase(key);
        } else {
            std::cerr << "[SAGE][Settings] settings.json: '" << key << "' " << error << "; using the default\n";
        }
    } else if (auto it = m_values.find(key); it != m_values.end()) {
        json ok;
        if (!validate(m_defs[key], it->second, ok, error)) {
            m_unknown[key] = it->second;
            m_values.erase(it);
        } else {
            it->second = ok;
        }
    }
}

bool Settings::declareFromJson(const std::string& jsonText, const std::string& sourceName, std::string& error) {
    const json root = json::parse(jsonText, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        error = sourceName + ": not a valid JSON object";
        return false;
    }
    if (root.contains("settings")) {
        if (!root["settings"].is_array()) {
            error = sourceName + ": \"settings\" must be an array";
            return false;
        }
        std::size_t i = 0;
        for (const json& s : root["settings"]) {
            const std::string where = sourceName + ": settings[" + std::to_string(i++) + "]";
            if (!s.is_object() || !s.contains("key") || !s["key"].is_string() || s["key"].get<std::string>().find('.') == std::string::npos) {
                error = where + ": needs a \"key\" like \"category.name\"";
                return false;
            }
            SettingDef d;
            d.key = s["key"].get<std::string>();
            if (!parseType(s.value("type", std::string("bool")), d.type)) {
                error = where + ".type: use bool, int, float, choice or string";
                return false;
            }
            if (!s.contains("default")) {
                error = where + ": missing \"default\"";
                return false;
            }
            d.defaultValue = s["default"];
            d.minValue = s.value("min", 0.0);
            d.maxValue = s.value("max", d.type == SettingDef::Type::Int ? 100.0 : 1.0);
            d.step = s.value("step", 0.0);
            if (s.contains("choices") && s["choices"].is_array()) {
                for (const json& c : s["choices"]) {
                    if (c.is_string()) d.choices.push_back(c.get<std::string>());
                }
            }
            if (d.type == SettingDef::Type::Choice && d.choices.empty()) {
                error = where + ": a choice setting needs a \"choices\" array";
                return false;
            }
            d.label = s.value("label", d.key);
            d.description = s.value("description", std::string());
            d.unit = s.value("unit", std::string());
            d.requiresRestart = s.value("requiresRestart", false);
            declare(std::move(d));
        }
    }
    if (root.contains("presets") && root["presets"].is_object()) {
        for (const auto& [presetKey, names] : root["presets"].items()) {
            if (!names.is_object()) continue;
            for (const auto& [name, values] : names.items()) definePreset(presetKey, name, values);
        }
    }
    return true;
}

const SettingDef* Settings::definition(const std::string& key) const {
    const auto it = m_defs.find(key);
    return it == m_defs.end() ? nullptr : &it->second;
}

std::vector<const SettingDef*> Settings::list(const std::string& category) const {
    std::vector<const SettingDef*> out;
    for (const auto& [key, def] : m_defs) {
        if (category.empty() || def.category() == category) out.push_back(&def);
    }
    std::sort(out.begin(), out.end(), [](const SettingDef* a, const SettingDef* b) { return a->order < b->order; });
    return out;
}

std::vector<std::string> Settings::categories() const {
    std::vector<std::pair<int, std::string>> firstSeen;
    for (const auto& [key, def] : m_defs) {
        const std::string c = def.category();
        auto it = std::find_if(firstSeen.begin(), firstSeen.end(), [&](const auto& p) { return p.second == c; });
        if (it == firstSeen.end()) firstSeen.push_back({def.order, c});
        else it->first = std::min(it->first, def.order);
    }
    std::sort(firstSeen.begin(), firstSeen.end());
    std::vector<std::string> out;
    for (auto& p : firstSeen) out.push_back(p.second);
    return out;
}

// ---------------------------------------------------------------------------------------
// Values
// ---------------------------------------------------------------------------------------

bool Settings::validate(const SettingDef& def, const json& in, json& out, std::string& error) const {
    switch (def.type) {
    case SettingDef::Type::Bool:
        if (!in.is_boolean()) {
            error = "expected true or false";
            return false;
        }
        out = in;
        return true;
    case SettingDef::Type::Int:
    case SettingDef::Type::Float: {
        if (!in.is_number()) {
            error = std::string("expected a number (") + typeName(def.type) + ")";
            return false;
        }
        double v = std::clamp(in.get<double>(), def.minValue, def.maxValue);
        if (def.type == SettingDef::Type::Int) out = static_cast<int>(std::lround(v));
        else out = v;
        return true;
    }
    case SettingDef::Type::Choice: {
        if (!in.is_string() || std::find(def.choices.begin(), def.choices.end(), in.get<std::string>()) == def.choices.end()) {
            std::string list;
            for (const auto& c : def.choices) list += (list.empty() ? "" : ", ") + c;
            error = "expected one of: " + list;
            return false;
        }
        out = in;
        return true;
    }
    case SettingDef::Type::String:
        if (!in.is_string()) {
            error = "expected text";
            return false;
        }
        out = in;
        return true;
    }
    error = "unknown type";
    return false;
}

json Settings::value(const std::string& key) const {
    if (auto o = m_overrides.find(key); o != m_overrides.end()) return o->second;
    if (auto v = m_values.find(key); v != m_values.end()) return v->second;
    if (auto d = m_defs.find(key); d != m_defs.end()) return d->second.defaultValue;
    return nullptr;
}

bool Settings::getBool(const std::string& key, bool fallback) const {
    const json v = value(key);
    return v.is_boolean() ? v.get<bool>() : fallback;
}
int Settings::getInt(const std::string& key, int fallback) const {
    const json v = value(key);
    return v.is_number() ? static_cast<int>(std::lround(v.get<double>())) : fallback;
}
float Settings::getFloat(const std::string& key, float fallback) const {
    const json v = value(key);
    return v.is_number() ? v.get<float>() : fallback;
}
std::string Settings::getString(const std::string& key, const std::string& fallback) const {
    const json v = value(key);
    return v.is_string() ? v.get<std::string>() : fallback;
}

void Settings::notify(const std::string& key) {
    ++m_revision;
    m_dirty = true;
    for (const Listener& l : m_listeners) l(key);
    if (!m_applyingPreset) markPresetsCustom(key); // Reported after the change that caused it
}

bool Settings::set(const std::string& key, const json& v, std::string* error) {
    const auto it = m_defs.find(key);
    if (it == m_defs.end()) {
        if (error) *error = "unknown setting '" + key + "'";
        return false;
    }
    std::string err;
    json ok;
    if (!validate(it->second, v, ok, err)) {
        if (error) *error = key + ": " + err;
        return false;
    }
    const json before = value(key);
    m_overrides.erase(key);
    m_unknown.erase(key); // A value kept aside by declare() is replaced by the player's choice
    if (ok == it->second.defaultValue) m_values.erase(key);
    else m_values[key] = ok;
    if (before != ok) notify(key);
    return true;
}

void Settings::resetToDefault(const std::string& key) {
    if (!m_defs.count(key)) return;
    const json before = value(key);
    m_unknown.erase(key);
    m_values.erase(key);
    m_overrides.erase(key);
    if (before != value(key)) notify(key);
}

void Settings::resetCategory(const std::string& category) {
    for (const SettingDef* d : list(category)) resetToDefault(d->key);
}

void Settings::setOverride(const std::string& key, const json& v) {
    const auto it = m_defs.find(key);
    if (it == m_defs.end()) return;
    std::string err;
    json ok;
    if (!validate(it->second, v, ok, err)) {
        std::cerr << "[SAGE][Settings] Ignoring override " << key << ": " << err << "\n";
        return;
    }
    m_overrides[key] = ok;
    ++m_revision;
    for (const Listener& l : m_listeners) l(key);
}

// ---------------------------------------------------------------------------------------
// Presets
// ---------------------------------------------------------------------------------------

void Settings::definePreset(const std::string& presetKey, const std::string& name, const json& values) {
    auto& slot = m_presets[presetKey][name];
    slot = values.is_object() ? values : json::object();
}

bool Settings::applyPreset(const std::string& presetKey, const std::string& name) {
    const auto pk = m_presets.find(presetKey);
    if (pk == m_presets.end()) return false;
    const auto preset = pk->second.find(name);
    if (preset == pk->second.end()) return false;
    m_applyingPreset = true;
    for (const auto& [key, v] : preset->second.items()) set(key, v);
    set(presetKey, name);
    m_applyingPreset = false;
    return true;
}

void Settings::markPresetsCustom(const std::string& changedKey) {
    for (const auto& [presetKey, names] : m_presets) {
        if (changedKey == presetKey) continue;
        bool controlled = false;
        for (const auto& [name, values] : names) controlled |= values.contains(changedKey);
        if (!controlled) continue;
        const SettingDef* d = definition(presetKey);
        if (d && std::find(d->choices.begin(), d->choices.end(), "custom") != d->choices.end() &&
            getString(presetKey) != "custom") {
            m_applyingPreset = true;
            set(presetKey, "custom");
            m_applyingPreset = false;
        }
    }
}

// ---------------------------------------------------------------------------------------
// Sections and files
// ---------------------------------------------------------------------------------------

json Settings::section(const std::string& name) const {
    return m_sections.contains(name) ? m_sections[name] : json();
}

void Settings::setSection(const std::string& name, json data) {
    if (m_sections.contains(name) && m_sections[name] == data) return;
    m_sections[name] = std::move(data);
    m_dirty = true;
    ++m_revision;
}

bool Settings::load(const fs::path& file, std::string* error) {
    std::error_code ec;
    if (!fs::exists(file, ec)) return true; // First run: defaults
    std::ifstream in(file, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    const json root = json::parse(ss.str(), nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        const std::string msg = file.string() + ": settings file is not valid JSON; using defaults (the file will be rewritten)";
        std::cerr << "[SAGE][Settings] " << msg << "\n";
        if (error) *error = msg;
        return false;
    }
    if (root.contains("values") && root["values"].is_object()) {
        for (const auto& [key, v] : root["values"].items()) {
            const auto it = m_defs.find(key);
            if (it == m_defs.end()) {
                m_unknown[key] = v; // Keep for later declarations / other games
                continue;
            }
            std::string err;
            json ok;
            if (validate(it->second, v, ok, err)) {
                m_values[key] = ok;
            } else {
                std::cerr << "[SAGE][Settings] " << file.string() << ": '" << key << "' " << err << "; using the default\n";
            }
        }
    }
    if (root.contains("sections") && root["sections"].is_object()) m_sections = root["sections"];
    ++m_revision;
    for (const Listener& l : m_listeners) l("");
    m_dirty = false;
    return true;
}

bool Settings::save(const fs::path& file, std::string* error) const {
    json values = m_unknown;
    for (const auto& [key, v] : m_values) values[key] = v;
    const json root = {{"version", 1}, {"values", values}, {"sections", m_sections}};
    std::error_code ec;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    fs::path tmp = file;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            if (error) *error = "cannot write " + tmp.string();
            return false;
        }
        out << root.dump(2) << "\n";
    }
    fs::rename(tmp, file, ec);
    if (ec) {
        fs::remove(file, ec);
        fs::rename(tmp, file, ec);
    }
    if (ec) {
        if (error) *error = "cannot replace " + file.string() + ": " + ec.message();
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------
// Engine settings
// ---------------------------------------------------------------------------------------

void declareEngineSettings(Settings& s) {
    using T = SettingDef::Type;
    const auto add = [&](const char* key, T type, json def, const char* label, double mn = 0, double mx = 1, double step = 0,
                         std::vector<std::string> choices = {}, const char* unit = "", const char* desc = "",
                         bool restart = false) {
        SettingDef d;
        d.key = key;
        d.type = type;
        d.defaultValue = std::move(def);
        d.label = label;
        d.minValue = mn;
        d.maxValue = mx;
        d.step = step;
        d.choices = std::move(choices);
        d.unit = unit;
        d.description = desc;
        d.requiresRestart = restart;
        s.declare(std::move(d));
    };
    // Graphics
    add("graphics.preset", T::Choice, "high", "Quality preset", 0, 0, 0, {"low", "medium", "high", "ultra", "custom"}, "",
        "Sets many options at once. Changing any of them switches to Custom.");
    add("graphics.displayMode", T::Choice, "windowed", "Display mode", 0, 0, 0, {"windowed", "borderless", "fullscreen"});
    add("graphics.vsync", T::Bool, true, "VSync", 0, 0, 0, {}, "", "Sync to the monitor refresh rate (no tearing).");
    add("graphics.fpsLimit", T::Int, 0, "Frame rate limit", 0, 360, 10, {}, "fps", "0 = unlimited");
    add("graphics.fov", T::Float, 72.0, "Field of view", 50, 110, 1, {}, "°");
    add("graphics.renderDistance", T::Int, 8, "Render distance", 3, 24, 1, {}, "chunks", "Each chunk is 16 m.");
    add("graphics.shadows", T::Bool, true, "Shadows");
    add("graphics.ssao", T::Bool, true, "Ambient occlusion (SSAO)");
    add("graphics.ssr", T::Bool, true, "Reflections (SSR)");
    add("graphics.bloom", T::Bool, true, "Bloom");
    add("graphics.godRays", T::Bool, true, "God rays");
    add("graphics.fxaa", T::Bool, true, "Anti-aliasing (FXAA)");
    add("graphics.cloudShadows", T::Bool, true, "Cloud shadows");
    add("graphics.bevelStrength", T::Float, 1.0, "Block edge bevel", 0, 1.5, 0.05, {}, "", "How rounded block edges look.");
    add("graphics.normalMaps", T::Float, 1.0, "Surface detail", 0, 1.5, 0.05, {}, "", "Strength of block normal maps.");
    add("graphics.brightness", T::Float, 1.0, "Brightness", 0.5, 1.5, 0.05);
    // Audio
    add("audio.master", T::Float, 0.9, "Master volume", 0, 1, 0.05, {}, "%");
    add("audio.effects", T::Float, 1.0, "Effects", 0, 1, 0.05, {}, "%");
    add("audio.ambience", T::Float, 0.8, "Ambience", 0, 1, 0.05, {}, "%");
    add("audio.music", T::Float, 0.7, "Music", 0, 1, 0.05, {}, "%");
    add("audio.ui", T::Float, 0.8, "Interface", 0, 1, 0.05, {}, "%");
    add("audio.muteUnfocused", T::Bool, true, "Mute when in background");
    // Controls
    add("controls.mouseSensitivity", T::Float, 1.0, "Mouse sensitivity", 0.1, 3, 0.05);
    add("controls.invertY", T::Bool, false, "Invert mouse Y");
    add("controls.toggleSprint", T::Bool, false, "Toggle sprint", 0, 0, 0, {}, "", "Press once instead of holding.");
    add("controls.gamepadLookSpeed", T::Float, 1.0, "Gamepad look speed", 0.2, 3, 0.05);
    add("controls.stickDeadzone", T::Float, 0.18, "Stick dead zone", 0.05, 0.4, 0.01, {}, "", "Ignore small stick movements (worn sticks drift).");
    // Accessibility
    add("accessibility.uiScale", T::Float, 1.0, "Interface scale", 0.75, 2.0, 0.05);
    add("accessibility.reduceMotion", T::Bool, false, "Reduce camera motion", 0, 0, 0, {}, "", "Less head bob and shake.");
    add("accessibility.subtitles", T::Bool, true, "Subtitles");

    const json low = {{"graphics.renderDistance", 5}, {"graphics.shadows", false}, {"graphics.ssao", false},
                      {"graphics.ssr", false}, {"graphics.bloom", false}, {"graphics.godRays", false},
                      {"graphics.cloudShadows", false}, {"graphics.normalMaps", 0.0}};
    const json medium = {{"graphics.renderDistance", 7}, {"graphics.shadows", true}, {"graphics.ssao", false},
                         {"graphics.ssr", false}, {"graphics.bloom", true}, {"graphics.godRays", false},
                         {"graphics.cloudShadows", true}, {"graphics.normalMaps", 1.0}};
    const json high = {{"graphics.renderDistance", 8}, {"graphics.shadows", true}, {"graphics.ssao", true},
                       {"graphics.ssr", true}, {"graphics.bloom", true}, {"graphics.godRays", true},
                       {"graphics.cloudShadows", true}, {"graphics.normalMaps", 1.0}};
    const json ultra = {{"graphics.renderDistance", 12}, {"graphics.shadows", true}, {"graphics.ssao", true},
                        {"graphics.ssr", true}, {"graphics.bloom", true}, {"graphics.godRays", true},
                        {"graphics.cloudShadows", true}, {"graphics.normalMaps", 1.0}};
    s.definePreset("graphics.preset", "low", low);
    s.definePreset("graphics.preset", "medium", medium);
    s.definePreset("graphics.preset", "high", high);
    s.definePreset("graphics.preset", "ultra", ultra);
}

} // namespace sage
