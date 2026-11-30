#include "sage/scripting/lua_engine.h"

#include "scripting/lua_voxel_api.h"
#include "sage/core/localization.h"
#include "scripting/lua_gameui_api.h"
#include "scripting/lua_i18n_api.h"
#include "scripting/lua_worlds_api.h"

#include "sage/core/settings.h"
#include "sage/platform/input_actions.h"

#include "sage/audio/audio_engine.h"
#include "sage/physics/physics_world.h"
#include "sage/platform/input.h"
#include "sage/world/world.h"

#include <nlohmann/json.hpp>
#include <sol/sol.hpp>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <unordered_map>
#include <vector>

namespace sage {

namespace fs = std::filesystem;

namespace {

// ---------------------------------------------------------------------------
// Runaway-script watchdog
// ---------------------------------------------------------------------------
// A `while true do end` in any resource used to freeze the whole engine forever.
// A Lua count hook now checks a wall-clock deadline every N VM instructions and
// raises a normal Lua error when a callback blows its budget. The error flows
// through the usual protected-call path: the resource is paused, the message names
// the callback, and fixing + saving the script hot-reloads it as usual.
using WatchdogClock = std::chrono::steady_clock;

constexpr int kWatchdogInstructionInterval = 100000;          // ~0.1-1 ms of Lua work between checks
constexpr std::chrono::milliseconds kLoadBudget{8000};        // Script load + onStart (world generation is allowed to be slow)
constexpr std::chrono::milliseconds kCallbackBudget{1000};    // onTick / onRenderUI / onShutdown per call

struct WatchdogState {
    bool armed = false;
    WatchdogClock::time_point deadline{};
    long long budgetMs = 0;
};
WatchdogState g_watchdog;

void watchdogHook(lua_State* L, lua_Debug* /*ar*/) {
    if (g_watchdog.armed && WatchdogClock::now() > g_watchdog.deadline) {
        g_watchdog.armed = false; // Disarm so the error handler itself can run.
        luaL_error(L,
            "script exceeded its %d ms time budget (infinite loop?). "
            "Resource paused: fix the script and save (or press F5) to reload.",
            static_cast<int>(g_watchdog.budgetMs));
    }
}

// RAII guard: arms the watchdog for the duration of one host -> Lua call.
class WatchdogScope {
public:
    explicit WatchdogScope(std::chrono::milliseconds budget) {
        g_watchdog.armed = true;
        g_watchdog.budgetMs = budget.count();
        g_watchdog.deadline = WatchdogClock::now() + budget;
    }
    ~WatchdogScope() { g_watchdog.armed = false; }
    WatchdogScope(const WatchdogScope&) = delete;
    WatchdogScope& operator=(const WatchdogScope&) = delete;
};

// Removes base-library functions that let a resource escape the sandbox:
//  * dofile / loadfile read arbitrary files from disk;
//  * load / loadstring with binary chunks accept precompiled bytecode, which Lua
//    does NOT verify (malformed bytecode can corrupt memory). Text chunks still work.
void applySandbox(sol::state& lua) {
    lua.safe_script(R"LUA(
        dofile = nil
        loadfile = nil
        local rawLoad = load
        load = function(chunk, chunkName, _mode, env)
            return rawLoad(chunk, chunkName, "t", env)
        end
    )LUA");
    lua_sethook(lua.lua_state(), watchdogHook, LUA_MASKCOUNT, kWatchdogInstructionInterval);
}

MouseButton mouseButtonFromName(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    if (lower == "right" || lower == "rmb") return MouseButton::Right;
    if (lower == "middle" || lower == "mmb") return MouseButton::Middle;
    return MouseButton::Left;
}

} // namespace

struct LoadedResource {
    std::string name;
    std::string version;
    std::string author;
    fs::path rootDir;
    sol::environment env;
    sol::protected_function onStart;
    sol::protected_function onTick;
    sol::protected_function onRenderUI;
    sol::protected_function onShutdown;
    bool active = false;
};

struct LuaEngine::Impl {
    fs::path resourcesRoot;
    World* world = nullptr;
    PhysicsWorld* physics = nullptr;
    AudioEngine* audio = nullptr;
    const InputState* input = nullptr;
    Settings* settings = nullptr;
    InputActions* actions = nullptr;
    GameUI* gameUi = nullptr;
    Localization* localization = nullptr;
    fs::path engineLangFolder;
    WorldsApiState worlds; // Survives script reloads (the open world stays open)
    // Translated text for `key`, else `fallback` (the untranslated label from JSON/C++).
    std::string tr(const std::string& key, const std::string& fallback) const {
        return localization ? localization->translate(key, fallback) : fallback;
    }
    LuaHostCallbacks callbacks;

    std::unique_ptr<sol::state> lua;
    std::vector<LoadedResource> resources;
    std::unordered_map<std::string, fs::file_time_type> watchedTimestamps;
    std::size_t reloadCount = 0;
    std::string onlyResourceFilter;

    void bindSageApi(sol::state& state) {
        // --- sage.* namespace ---
        sol::table sageTbl = state.create_named_table("sage");
        sageTbl.set_function("log", [](const std::string& message) {
            std::cout << "[Lua] " << message << "\n";
        });
        sageTbl.set_function("getTime", [this]() -> double {
            return callbacks.getTimeSeconds ? callbacks.getTimeSeconds() : 0.0;
        });
        sageTbl.set_function("getRealTime", [this]() -> double {
            return callbacks.getRealTimeSeconds ? callbacks.getRealTimeSeconds() : 0.0;
        });
        sageTbl.set_function("setTitle", [this](const std::string& title) {
            if (callbacks.setWindowTitle) {
                callbacks.setWindowTitle(title);
            }
        });
        // True during --benchmark / --smoke-test / --screenshot runs: games skip intros and
        // splash screens so measurements show the real menu or game.
        sageTbl.set_function("isMeasuring", [this]() -> bool {
            return callbacks.isMeasuring && callbacks.isMeasuring();
        });
        sageTbl.set_function("quit", [this]() {
            if (callbacks.requestQuit) {
                callbacks.requestQuit();
            }
        });
        // NOTE: sage.saveData / loadData / deleteData are NOT global. Each resource gets its
        // own copies bound to its own save folder (see bindResourceSaves), so two resources
        // can never read or overwrite each other's saves, even with the same key.
        sageTbl.set_function("fileExists", [this](const std::string& relPath) -> bool {
            // Only project-relative paths: scripts must not probe the rest of the user's disk.
            if (relPath.empty()) return false;
            const fs::path requested(relPath);
            if (requested.is_absolute() || requested.has_root_name()) return false;
            for (const auto& part : requested) {
                if (part == "..") return false;
            }
            std::error_code ec;
            if (fs::exists(requested, ec)) return true;
            return fs::exists(resourcesRoot.parent_path() / requested, ec);
        });

        // --- input.* namespace ---
        sol::table inputTbl = state.create_named_table("input");
        inputTbl.set_function("isKeyDown", [this](const std::string& keyName) -> bool {
            if (callbacks.isUiCapturingKeyboard && callbacks.isUiCapturingKeyboard()) {
                return false;
            }
            return input ? input->isKeyDown(keyFromName(keyName)) : false;
        });
        inputTbl.set_function("wasKeyPressed", [this](const std::string& keyName) -> bool {
            if (callbacks.isUiCapturingKeyboard && callbacks.isUiCapturingKeyboard()) {
                return false;
            }
            return input ? input->wasKeyPressedThisTick(keyFromName(keyName)) : false;
        });
        inputTbl.set_function("wasKeyReleased", [this](const std::string& keyName) -> bool {
            return input ? input->wasKeyReleasedThisTick(keyFromName(keyName)) : false;
        });
        inputTbl.set_function("isMouseDown", [this](const std::string& btnName) -> bool {
            if (callbacks.isUiCapturingMouse && callbacks.isUiCapturingMouse()) {
                return false;
            }
            return input ? input->isMouseButtonDown(mouseButtonFromName(btnName)) : false;
        });
        inputTbl.set_function("getMouseDelta", [this]() -> std::tuple<float, float> {
            if (!input || (callbacks.isUiCapturingMouse && callbacks.isUiCapturingMouse())) {
                return {0.0f, 0.0f};
            }
            return {input->tickMouseDeltaX(), input->tickMouseDeltaY()};
        });

        inputTbl.set_function("wasMousePressed", [this](const std::string& btnName) -> bool {
            if (callbacks.isUiCapturingMouse && callbacks.isUiCapturingMouse()) {
                return false;
            }
            return input ? input->wasMouseButtonPressedThisTick(mouseButtonFromName(btnName)) : false;
        });
        inputTbl.set_function("getMouseWheel", [this]() -> float {
            if (!input || (callbacks.isUiCapturingMouse && callbacks.isUiCapturingMouse())) {
                return 0.0f;
            }
            return input->tickMouseWheel();
        });
        // Mouse look: hides the cursor and keeps it in the window. Remember to unlock for menus.
        inputTbl.set_function("setMouseLocked", [this](bool locked) {
            if (callbacks.setMouseLocked) callbacks.setMouseLocked(locked);
        });
        inputTbl.set_function("isMouseLocked", [this]() -> bool {
            return callbacks.isMouseLocked ? callbacks.isMouseLocked() : false;
        });

        // --- Gamepad (the first connected one; docs/settings_and_input.md) ---
        inputTbl.set_function("isGamepadConnected", [this]() -> bool { return input && input->gamepadConnected(); });
        // "LeftX", "LeftY", "RightX", "RightY" (-1..1, dead zone applied; Y is down-positive)
        // or "LeftTrigger", "RightTrigger" (0..1).
        inputTbl.set_function("getGamepadAxis", [this](const std::string& name) -> float {
            const PadAxis a = padAxisFromName(name);
            return (input && a != PadAxis::Count) ? input->padAxis(a) : 0.0f;
        });
        inputTbl.set_function("isGamepadDown", [this](const std::string& name) -> bool {
            const PadButton b = padButtonFromName(name);
            return input && b != PadButton::Count && input->isPadDown(b);
        });
        inputTbl.set_function("wasGamepadPressed", [this](const std::string& name) -> bool {
            const PadButton b = padButtonFromName(name);
            return input && b != PadButton::Count && input->wasPadPressedThisTick(b);
        });

        // --- Input actions (rebindable controls; docs/settings_and_input.md) ---
        inputTbl.set_function("isActionDown", [this](const std::string& name) -> bool {
            if (!actions || !input || (callbacks.isUiCapturingKeyboard && callbacks.isUiCapturingKeyboard())) return false;
            return actions->isDown(name, *input);
        });
        inputTbl.set_function("wasActionPressed", [this](const std::string& name) -> bool {
            if (!actions || !input || (callbacks.isUiCapturingKeyboard && callbacks.isUiCapturingKeyboard())) return false;
            return actions->wasPressed(name, *input);
        });
        inputTbl.set_function("wasActionReleased", [this](const std::string& name) -> bool {
            return actions && input && actions->wasReleased(name, *input);
        });
        inputTbl.set_function("actions", [this](sol::this_state ts) -> sol::table {
            sol::state_view lua(ts);
            sol::table out = lua.create_table();
            if (!actions) return out;
            int i = 1;
            for (const InputActions::Action& a : actions->actions()) {
                sol::table t = lua.create_table();
                t["name"] = a.name;
                t["label"] = tr("action." + a.name, a.label);
                t["category"] = tr("actionCategory." + a.category, a.category);
                t["categoryId"] = a.category; // Untranslated, for grouping
                sol::table b = lua.create_table();
                sol::table d = lua.create_table();
                for (int s = 0; s < InputActions::kSlots; ++s) {
                    b[s + 1] = a.bindings[static_cast<std::size_t>(s)].name();
                    d[s + 1] = a.defaults[static_cast<std::size_t>(s)].name();
                }
                t["bindings"] = b;
                t["defaults"] = d;
                out[i++] = t;
            }
            return out;
        });
        // Slot 1 = primary, 2 = secondary. The next key/mouse press becomes the binding;
        // Escape cancels. Poll input.isRebinding() to know when it's done.
        inputTbl.set_function("startRebind", [this](const std::string& name, sol::optional<int> slot) {
            if (actions) actions->startCapture(name, slot.value_or(1) - 1);
        });
        inputTbl.set_function("cancelRebind", [this]() {
            if (actions) actions->cancelCapture();
        });
        inputTbl.set_function("isRebinding", [this]() -> bool { return actions && actions->isCapturing(); });
        inputTbl.set_function("setBinding", [this](const std::string& name, int slot, const std::string& binding) -> bool {
            if (!actions) return false;
            const InputBinding b = InputBinding::parse(binding);
            if (!binding.empty() && !b.isSet()) return false;
            const bool ok = actions->bind(name, slot - 1, b);
            if (ok && settings) settings->setSection("bindings", actions->saveOverrides());
            return ok;
        });
        inputTbl.set_function("resetBindings", [this](sol::optional<std::string> name) {
            if (!actions) return;
            actions->resetToDefaults(name.value_or(""));
            if (settings) settings->setSection("bindings", actions->saveOverrides());
        });
        // Other actions (same category) already using a binding, e.g. before confirming.
        inputTbl.set_function("bindingConflicts", [this](sol::this_state ts, const std::string& name, const std::string& binding) {
            sol::state_view lua(ts);
            sol::table out = lua.create_table();
            if (!actions) return out;
            int i = 1;
            for (const std::string& c : actions->conflicts(name, InputBinding::parse(binding))) out[i++] = c;
            return out;
        });

        // --- settings.* namespace (player options saved in settings.json) ---
        sol::table settingsTbl = state.create_named_table("settings");
        const auto toLua = [](sol::state_view lua, const nlohmann::json& v) -> sol::object {
            if (v.is_boolean()) return sol::make_object(lua, v.get<bool>());
            if (v.is_number_integer()) return sol::make_object(lua, v.get<int>());
            if (v.is_number()) return sol::make_object(lua, v.get<double>());
            if (v.is_string()) return sol::make_object(lua, v.get<std::string>());
            return sol::make_object(lua, sol::lua_nil);
        };
        settingsTbl.set_function("get", [this, toLua](sol::this_state ts, const std::string& key) -> sol::object {
            return toLua(sol::state_view(ts), settings ? settings->value(key) : nlohmann::json());
        });
        settingsTbl.set_function("set", [this](const std::string& key, sol::object value) -> std::tuple<bool, std::string> {
            if (!settings) return {false, "settings unavailable"};
            nlohmann::json v;
            if (value.is<bool>()) v = value.as<bool>();
            else if (value.is<double>()) v = value.as<double>();
            else if (value.is<std::string>()) v = value.as<std::string>();
            else return {false, key + ": unsupported value type"};
            std::string error;
            const bool ok = settings->set(key, v, &error);
            return {ok, error};
        });
        settingsTbl.set_function("reset", [this](const std::string& keyOrCategory) {
            if (!settings) return;
            if (settings->has(keyOrCategory)) settings->resetToDefault(keyOrCategory);
            else settings->resetCategory(keyOrCategory);
        });
        settingsTbl.set_function("applyPreset", [this](const std::string& presetKey, const std::string& name) -> bool {
            return settings && settings->applyPreset(presetKey, name);
        });
        settingsTbl.set_function("categories", [this](sol::this_state ts) -> sol::table {
            sol::state_view lua(ts);
            sol::table out = lua.create_table();
            if (!settings) return out;
            int i = 1;
            for (const std::string& c : settings->categories()) out[i++] = c;
            return out;
        });
        // Everything a settings screen needs to draw one category's options.
        settingsTbl.set_function("list", [this, toLua](sol::this_state ts, sol::optional<std::string> category) -> sol::table {
            sol::state_view lua(ts);
            sol::table out = lua.create_table();
            if (!settings) return out;
            int i = 1;
            for (const SettingDef* d : settings->list(category.value_or(""))) {
                sol::table t = lua.create_table();
                static const char* kTypes[] = {"bool", "int", "float", "choice", "string"};
                t["key"] = d->key;
                t["type"] = kTypes[static_cast<int>(d->type)];
                // Labels come translated when the language files have them (docs/translations.md):
                // setting.<key>.label / .description, setting.<key>.choices.<c> or choice.<c>, unit.<u>.
                const std::string base = "setting." + d->key;
                t["label"] = tr(base + ".label", d->label);
                t["description"] = d->description.empty() ? d->description : tr(base + ".description", d->description);
                t["unit"] = d->unit.empty() ? d->unit : tr("unit." + d->unit, d->unit);
                t["min"] = d->minValue;
                t["max"] = d->maxValue;
                t["step"] = d->step;
                t["requiresRestart"] = d->requiresRestart;
                t["overridden"] = settings->isOverridden(d->key);
                sol::table choices = lua.create_table();
                sol::table choiceLabels = lua.create_table();
                for (std::size_t c = 0; c < d->choices.size(); ++c) {
                    const std::string& id = d->choices[c];
                    choices[c + 1] = id;
                    std::string label = id;
                    if (d->key == "accessibility.language" && localization) label = localization->languageName(id);
                    else label = tr(base + ".choices." + id, tr("choice." + id, id));
                    choiceLabels[c + 1] = label;
                }
                t["choices"] = choices;
                t["choiceLabels"] = choiceLabels; // Same order as choices, ready to show
                t["value"] = toLua(lua, settings->value(d->key));
                t["default"] = toLua(lua, d->defaultValue);
                out[i++] = t;
            }
            return out;
        });

        // --- gameui.* namespace (scripting/lua_gameui_api.cpp) ---
        bindGameUiLuaApi(state, [this]() { return gameUi; });
        // --- worlds.* namespace (saved worlds; scripting/lua_worlds_api.cpp) ---
        bindWorldsLuaApi(state, [this]() { return world; }, &worlds, [this]() {
            return callbacks.getRealTimeSeconds ? callbacks.getRealTimeSeconds() : 0.0;
        });
        // --- i18n.* namespace (scripting/lua_i18n_api.cpp) ---
        bindI18nLuaApi(state, [this]() -> const Localization* { return localization; });

        // --- voxel.* namespace (scripting/lua_voxel_api.cpp) ---
        bindVoxelLuaApi(state, [this]() { return world; });

        // --- world.* namespace ---
        sol::table worldTbl = state.create_named_table("world");
        worldTbl.set_function("spawnBox", [this](const std::string& id, float x, float y, float z) -> std::string {
            return world ? world->spawnEntity(id, EntityShape::Box, {x, y, z}) : "";
        });
        worldTbl.set_function("spawnPlane", [this](const std::string& id, float x, float y, float z) -> std::string {
            return world ? world->spawnEntity(id, EntityShape::Plane, {x, y, z}) : "";
        });
        worldTbl.set_function("spawnWater", [this](const std::string& id, float x, float y, float z) -> std::string {
            return world ? world->spawnEntity(id, EntityShape::Water, {x, y, z}) : "";
        });
        worldTbl.set_function("spawnSphere", [this](const std::string& id, float x, float y, float z) -> std::string {
            return world ? world->spawnEntity(id, EntityShape::Sphere, {x, y, z}) : "";
        });
        worldTbl.set_function("spawnTriangle", [this](const std::string& id, float x, float y, float z) -> std::string {
            return world ? world->spawnEntity(id, EntityShape::Triangle, {x, y, z}) : "";
        });
        worldTbl.set_function("spawnRing", [this](const std::string& id, float x, float y, float z) -> std::string {
            return world ? world->spawnEntity(id, EntityShape::Ring, {x, y, z}) : "";
        });
        worldTbl.set_function("spawnModel", [this](const std::string& id, const std::string& path, float x, float y, float z) -> std::string {
            return world ? world->spawnModel(id, path, {x, y, z}) : "";
        });
        worldTbl.set_function("setPosition", [this](const std::string& id, float x, float y, float z) -> bool {
            return world ? world->setPosition(id, x, y, z) : false;
        });
        worldTbl.set_function("teleport", [this](const std::string& id, float x, float y, float z) -> bool {
            return world ? world->teleport(id, x, y, z) : false;
        });
        worldTbl.set_function("getPosition", [this](const std::string& id) -> std::tuple<float, float, float> {
            if (!world) {
                return {0.0f, 0.0f, 0.0f};
            }
            const Vec3 p = world->getPosition(id);
            return {p.x, p.y, p.z};
        });
        worldTbl.set_function("setRotation", [this](const std::string& id, float pitch, float yaw, float roll) -> bool {
            return world ? world->setRotation(id, pitch, yaw, roll) : false;
        });
        worldTbl.set_function("setScale", [this](const std::string& id, float x, float y, float z) -> bool {
            return world ? world->setScale(id, x, y, z) : false;
        });
        worldTbl.set_function("setColor", [this](const std::string& id, float r, float g, float b) -> bool {
            return world ? world->setColor(id, r, g, b) : false;
        });
        worldTbl.set_function("setEmissive", [this](const std::string& id, bool emissive) -> bool {
            return world ? world->setEmissive(id, emissive) : false;
        });
        worldTbl.set_function("setVisible", [this](const std::string& id, bool visible) -> bool {
            return world ? world->setVisible(id, visible) : false;
        });
        worldTbl.set_function("setTimeOfDay", [this](float hours) {
            if (world) {
                world->setTimeOfDay(hours);
            }
        });
        // Distance fog in metres: fully clear before `start`, densest at `finish`.
        worldTbl.set_function("setFog", [this](float start, float finish) {
            if (!world) return;
            world->sky().fogStart = std::max(0.0f, start);
            world->sky().fogEnd = std::max(world->sky().fogStart + 1.0f, finish);
        });
        worldTbl.set_function("setBloom", [this](bool enabled, sol::optional<float> intensity) {
            if (world) {
                world->sky().bloomEnabled = enabled;
                if (intensity.has_value()) {
                    world->sky().bloomIntensity = std::clamp(*intensity, 0.0f, 2.0f);
                }
            }
        });
        worldTbl.set_function("setFXAA", [this](bool enabled) {
            if (world) {
                world->sky().fxaaEnabled = enabled;
            }
        });
        worldTbl.set_function("setSSAO", [this](bool enabled) {
            if (world) {
                world->sky().ssaoEnabled = enabled;
            }
        });
        worldTbl.set_function("setGodRays", [this](bool enabled, sol::optional<float> intensity) {
            if (world) {
                world->sky().godRaysEnabled = enabled;
                if (intensity.has_value()) {
                    world->sky().godRayIntensity = std::clamp(*intensity, 0.0f, 1.5f);
                }
            }
        });
        worldTbl.set_function("setCloudShadows", [this](bool enabled) {
            if (world) {
                world->sky().cloudShadowsEnabled = enabled;
            }
        });
        worldTbl.set_function("setTerrainEnabled", [this](bool enabled) {
            if (world) {
                world->terrain().enabled = enabled;
                ++world->terrain().revision;
            }
        });
        worldTbl.set_function("setTerrainMode", [this](const std::string& modeName) {
            if (world) {
                // Switches between the built-in legacy presets. Data-driven terrain comes from the
                // scene JSON "terrain" block; "data" keeps it (no-op) if the scene defined one.
                if (modeName == "island" || modeName == "wilderness" || modeName == "echo_island") {
                    world->terrain().mode = TerrainSettings::kModeEchoIslandPreset;
                } else if (modeName == "data") {
                    if (world->terrain().mode != TerrainSettings::kModeDataDriven) {
                        std::cerr << "[SAGE][Lua] world.setTerrainMode(\"data\"): this scene has no data-driven terrain block\n";
                    }
                    return;
                } else {
                    world->terrain().mode = TerrainSettings::kModeStuntCityPreset;
                }
                ++world->terrain().revision;
            }
        });
        worldTbl.set_function("setSSR", [this](bool enabled, sol::optional<float> intensity) {
            if (world) {
                world->sky().ssrEnabled = enabled;
                if (intensity.has_value()) {
                    world->sky().ssrIntensity = std::clamp(*intensity, 0.0f, 1.5f);
                }
            }
        });
        worldTbl.set_function("setGrassEnabled", [this](bool enabled) {
            if (world) {
                world->sky().grassEnabled = enabled;
            }
        });
        worldTbl.set_function("setInstancingEnabled", [this](bool enabled) {
            if (world) {
                world->sky().instancedPropsEnabled = enabled;
            }
        });
        worldTbl.set_function("setGrassInteractPos", [this](float x, float y, float z) {
            if (world) {
                world->sky().grassInteractPos = {x, y, z};
            }
        });
        worldTbl.set_function("setLookAt", [this](const std::string& id, float tx, float ty, float tz, sol::optional<float> weight) -> bool {
            return world ? world->setLookAt(id, {tx, ty, tz}, weight.value_or(0.85f)) : false;
        });
        worldTbl.set_function("clearLookAt", [this](const std::string& id) -> bool {
            return world ? world->clearLookAt(id) : false;
        });
        worldTbl.set_function("triggerRagdoll", [this](const std::string& id, float ix, float iy, float iz, sol::optional<float> duration) -> bool {
            return world ? world->triggerRagdoll(id, {ix, iy, iz}, duration.value_or(2.4f)) : false;
        });
        worldTbl.set_function("getRagdollState", [this](const std::string& id) -> std::tuple<bool, float> {
            if (!world) {
                return {false, 0.0f};
            }
            return {world->isRagdollActive(id), world->getRagdollBlend(id)};
        });
        // Native C++20 Catmull-Rom 3D Spline Evaluator for AAA AI Traffic, Crowds, Rails & Cameras (v1.5.0)!
        worldTbl.set_function("evalSpline", [](const sol::table& pointsTbl, float tNorm, sol::optional<bool> closedOpt)
            -> std::tuple<float, float, float, float, float, float, float> {
            std::vector<Vec3> pts;
            const std::size_t count = pointsTbl.size();
            pts.reserve(count);
            for (std::size_t i = 1; i <= count; ++i) {
                sol::object obj = pointsTbl[i];
                if (!obj.is<sol::table>()) continue;
                sol::table pt = obj.as<sol::table>();
                const float px = pt.get_or(1, pt.get_or("x", 0.0f));
                const float py = pt.get_or(2, pt.get_or("y", 0.0f));
                const float pz = pt.get_or(3, pt.get_or("z", 0.0f));
                pts.push_back({px, py, pz});
            }
            if (pts.size() < 2) {
                if (pts.size() == 1) return {pts[0].x, pts[0].y, pts[0].z, 0.0f, 0.0f, 1.0f, 0.0f};
                return {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
            }

            const bool closed = closedOpt.value_or(true);
            const int n = static_cast<int>(pts.size());
            const int segCount = closed ? n : (n - 1);
            float u = closed ? std::fmod(tNorm, 1.0f) : std::clamp(tNorm, 0.0f, 1.0f);
            if (u < 0.0f) u += 1.0f;

            const float scaled = u * static_cast<float>(segCount);
            int seg = static_cast<int>(std::floor(scaled));
            if (seg >= segCount) seg = segCount - 1;
            const float s = scaled - static_cast<float>(seg);

            auto at = [&](int idx) -> const Vec3& {
                if (closed) {
                    int m = idx % n;
                    if (m < 0) m += n;
                    return pts[static_cast<std::size_t>(m)];
                }
                return pts[static_cast<std::size_t>(std::clamp(idx, 0, n - 1))];
            };

            const Vec3& p0 = at(seg - 1);
            const Vec3& p1 = at(seg);
            const Vec3& p2 = at(seg + 1);
            const Vec3& p3 = at(seg + 2);

            const float s2 = s * s;
            const float s3 = s2 * s;
            auto evalAxis = [&](float v0, float v1, float v2, float v3) -> float {
                return 0.5f * ((2.0f * v1) +
                    (-v0 + v2) * s +
                    (2.0f * v0 - 5.0f * v1 + 4.0f * v2 - v3) * s2 +
                    (-v0 + 3.0f * v1 - 3.0f * v2 + v3) * s3);
            };
            auto derivAxis = [&](float v0, float v1, float v2, float v3) -> float {
                return 0.5f * ((-v0 + v2) +
                    2.0f * (2.0f * v0 - 5.0f * v1 + 4.0f * v2 - v3) * s +
                    3.0f * (-v0 + 3.0f * v1 - 3.0f * v2 + v3) * s2);
            };

            const float x = evalAxis(p0.x, p1.x, p2.x, p3.x);
            const float y = evalAxis(p0.y, p1.y, p2.y, p3.y);
            const float z = evalAxis(p0.z, p1.z, p2.z, p3.z);
            float tx = derivAxis(p0.x, p1.x, p2.x, p3.x);
            float ty = derivAxis(p0.y, p1.y, p2.y, p3.y);
            float tz = derivAxis(p0.z, p1.z, p2.z, p3.z);
            const float tLen = std::sqrt(tx * tx + ty * ty + tz * tz);
            if (tLen > 1e-5f) {
                tx /= tLen; ty /= tLen; tz /= tLen;
            } else {
                tx = 0.0f; ty = 0.0f; tz = 1.0f;
            }
            const float yawDeg = std::atan2(tx, tz) * (180.0f / 3.14159265358979323846f);
            return {x, y, z, tx, ty, tz, yawDeg};
        });
        worldTbl.set_function("sampleTerrain", [this](float x, float z)
            -> std::tuple<float, float, float, float, int> {
            if (!world) {
                return {0.0f, 0.0f, 1.0f, 0.0f, 0};
            }
            const TerrainSample s = world->sampleTerrain(x, z);
            return {s.height, s.normal.x, s.normal.y, s.normal.z, s.biomeId};
        });
        worldTbl.set_function("setWeather", [this](float rainIntensity, sol::optional<float> wetness) {
            if (world) {
                const float r = std::clamp(rainIntensity, 0.0f, 1.0f);
                world->sky().rainIntensity = r;
                world->sky().wetness = std::clamp(wetness.value_or(r), 0.0f, 1.0f);
            }
        });
        worldTbl.set_function("setPointLight", [this](
            const std::string& id, float x, float y, float z, float r, float g, float b,
            sol::optional<float> radius, sol::optional<float> intensity) {
            if (world) {
                world->setPointLight(id, {x, y, z}, {r, g, b}, radius.value_or(18.0f), intensity.value_or(2.0f));
            }
        });
        worldTbl.set_function("removePointLight", [this](const std::string& id) -> bool {
            return world ? world->removePointLight(id) : false;
        });
        worldTbl.set_function("spawnParticles", [this](
            float x, float y, float z, float vx, float vy, float vz, float r, float g, float b, int count,
            sol::optional<float> size, sol::optional<float> life, sol::optional<bool> emissive, sol::optional<float> gravity) {
            if (world) {
                world->spawnParticles(
                    {x, y, z}, {vx, vy, vz}, {r, g, b}, count,
                    size.value_or(0.25f), life.value_or(0.65f), emissive.value_or(false), gravity.value_or(14.0f));
            }
        });
        worldTbl.set_function("sampleWater", [this](float x, float z)
            -> std::tuple<bool, float, float, float, float> {
            if (!world) {
                return {false, -10.0f, 0.0f, 0.0f, 0.0f};
            }
            const float t = callbacks.getTimeSeconds ? static_cast<float>(callbacks.getTimeSeconds()) : 0.0f;
            const WaterSampleResult w = world->sampleWater(x, z, t);
            return {w.inWater, w.surfaceY, w.seabedY, w.depth, w.shoreDist};
        });
        worldTbl.set_function("playAnimation", [this](
            const std::string& id,
            sol::optional<std::string> clipName,
            sol::optional<bool> loop,
            sol::optional<float> speed,
            sol::optional<float> blendSeconds) -> bool {
            return world ? world->playAnimation(
                id,
                clipName.value_or(""),
                loop.value_or(true),
                speed.value_or(1.0f),
                blendSeconds.value_or(0.18f)) : false;
        });
        worldTbl.set_function("stopAnimation", [this](const std::string& id) -> bool {
            return world ? world->stopAnimation(id) : false;
        });
        worldTbl.set_function("setAnimationSpeed", [this](const std::string& id, float speed) -> bool {
            return world ? world->setAnimationSpeed(id, speed) : false;
        });
        worldTbl.set_function("destroy", [this](const std::string& id) -> bool {
            return world ? world->destroy(id) : false;
        });
        worldTbl.set_function("clear", [this]() {
            if (world) {
                world->clear();
            }
        });

        // --- camera.* namespace ---
        sol::table cameraTbl = state.create_named_table("camera");
        cameraTbl.set_function("setPosition", [this](float x, float y, float z) {
            if (world) {
                world->camera().position = {x, y, z};
            }
        });
        cameraTbl.set_function("setTarget", sol::overload(
            [this](float x, float y, float z) {
                if (world) {
                    world->camera().target = {x, y, z};
                }
            },
            [this](float x, float z) {
                if (world) {
                    world->camera().target = {x, 0.0f, z};
                }
            }));
        cameraTbl.set_function("setFov", [this](float fovDegrees) {
            if (world) {
                world->camera().fovDegrees = std::clamp(fovDegrees, 25.0f, 110.0f);
            }
        });
        // Near/far clip distances in metres. A small near plane lets first-person hands and
        // tools close to the camera show up; keep far/near under ~100000 for depth precision.
        cameraTbl.set_function("setClipPlanes", [this](float nearPlane, float farPlane) {
            if (!world) return;
            const float n = std::clamp(nearPlane, 0.01f, 10.0f);
            world->camera().nearPlane = n;
            world->camera().farPlane = std::clamp(farPlane, n * 10.0f, 20000.0f);
        });
        cameraTbl.set_function("cut", [this]() {
            if (world) {
                world->snapCamera();
            }
        });

        // --- physics.* namespace (Jolt Physics 5.7) ---
        sol::table physTbl = state.create_named_table("physics");
        physTbl.set_function("addStaticBox", [this](const std::string& id, float px, float py, float pz, float hx, float hy, float hz) -> bool {
            return physics ? physics->addStaticBox(id, {px, py, pz}, {hx, hy, hz}) : false;
        });
        physTbl.set_function("addStaticDeck", [this](
            const std::string& id, float px, float py, float pz, float hx, float hy, float hz, sol::optional<float> yawDeg) -> bool {
            return physics ? physics->addStaticDeck(id, {px, py, pz}, {hx, hy, hz}, yawDeg.value_or(0.0f)) : false;
        });
        physTbl.set_function("addStaticCylinder", [this](const std::string& id, float px, float py, float pz, float radius, float height) -> bool {
            return physics ? physics->addStaticCylinder(id, {px, py, pz}, radius, height) : false;
        });
        physTbl.set_function("addStaticRamp", [this](
            const std::string& id, float px, float py, float pz, float w, float h, float l, float yawDeg) -> bool {
            return physics ? physics->addStaticRamp(id, {px, py, pz}, w, h, l, yawDeg) : false;
        });
        physTbl.set_function("addDynamicBox", [this](
            const std::string& id, float px, float py, float pz, float hx, float hy, float hz,
            sol::optional<float> mass, sol::optional<float> restitution, sol::optional<float> friction) -> bool {
            return physics ? physics->addDynamicBox(
                id, {px, py, pz}, {hx, hy, hz},
                mass.value_or(25.0f), restitution.value_or(0.28f), friction.value_or(0.65f)) : false;
        });
        physTbl.set_function("addDynamicSphere", [this](
            const std::string& id, float px, float py, float pz, float radius,
            sol::optional<float> mass, sol::optional<float> restitution, sol::optional<float> friction) -> bool {
            return physics ? physics->addDynamicSphere(
                id, {px, py, pz}, radius,
                mass.value_or(30.0f), restitution.value_or(0.55f), friction.value_or(0.45f)) : false;
        });
        physTbl.set_function("addDynamicCapsule", [this](
            const std::string& id, float px, float py, float pz, float radius, float halfHeight,
            sol::optional<float> mass, sol::optional<float> restitution, sol::optional<float> friction) -> bool {
            return physics ? physics->addDynamicCapsule(
                id, {px, py, pz}, radius, halfHeight,
                mass.value_or(10.0f), restitution.value_or(0.25f), friction.value_or(0.65f)) : false;
        });
        physTbl.set_function("addKinematicBox", [this](const std::string& id, float px, float py, float pz, float hx, float hy, float hz) -> bool {
            return physics ? physics->addKinematicBox(id, {px, py, pz}, {hx, hy, hz}) : false;
        });
        physTbl.set_function("moveKinematic", [this](
            const std::string& id, float px, float py, float pz, float pitch, float yaw, float roll, float dt) -> bool {
            return physics ? physics->moveKinematic(id, {px, py, pz}, {pitch, yaw, roll}, dt) : false;
        });
        physTbl.set_function("applyImpulse", [this](const std::string& id, float ix, float iy, float iz) -> bool {
            return physics ? physics->applyImpulse(id, {ix, iy, iz}) : false;
        });
        physTbl.set_function("applyExplosion", [this](float cx, float cy, float cz, float radius, float strength) -> int {
            return physics ? physics->applyExplosion({cx, cy, cz}, radius, strength) : 0;
        });
        physTbl.set_function("getSpeed", [this](const std::string& id) -> float {
            return physics ? physics->getLinearSpeed(id) : 0.0f;
        });
        physTbl.set_function("setGravity", [this](float gx, float gy, float gz) {
            if (physics) {
                physics->setGravity({gx, gy, gz});
            }
        });
        physTbl.set_function("raycast", [this](float ox, float oy, float oz, float dx, float dy, float dz, float maxDist)
            -> std::tuple<bool, float, float, float, std::string> {
            if (!physics) {
                return {false, 0.0f, 0.0f, 0.0f, ""};
            }
            const RaycastHit hit = physics->raycast({ox, oy, oz}, {dx, dy, dz}, maxDist);
            return {hit.hit, hit.position.x, hit.position.y, hit.position.z, hit.entityId};
        });
        physTbl.set_function("resolveCircleXZ", [this](
            float x, float y, float z, float radius, float vx, float vz, sol::optional<float> bounce)
            -> std::tuple<bool, float, float, float, float, std::string> {
            if (!physics) {
                return {false, x, z, vx, vz, ""};
            }
            const CircleCollisionResult r = physics->resolveCircleXZ(x, y, z, radius, vx, vz, bounce.value_or(0.32f));
            return {r.hit, r.x, r.z, r.vx, r.vz, r.hitEntityId};
        });
        physTbl.set_function("sampleRampSurface", [this](float x, float z)
            -> std::tuple<bool, float, float, float> {
            if (!physics) {
                return {false, 0.0f, 0.0f, 0.0f};
            }
            const RampSampleResult r = physics->sampleRampSurface(x, z);
            return {r.onRamp, r.groundY, r.rampHeight, r.rampYawDeg};
        });

        // --- audio.* namespace (miniaudio 0.11) ---
        sol::table audioTbl = state.create_named_table("audio");
        audioTbl.set_function("setVehicleProfile", [this](int profile) {
            if (audio) {
                audio->setVehicleProfile(profile);
            }
        });
        audioTbl.set_function("setVehicleState", [this](float rpm01, float throttle01, float drift01, float boost01, bool airborne) {
            if (audio) {
                audio->setVehicleState(rpm01, throttle01, drift01, boost01, airborne);
            }
        });
        audioTbl.set_function("playShiftPop", [this](sol::optional<float> intensity) {
            if (audio) {
                audio->playShiftPop(intensity.value_or(0.75f));
            }
        });
        audioTbl.set_function("playFootstep", [this](sol::optional<int> surface, sol::optional<float> intensity) {
            if (audio) {
                audio->playFootstep(surface.value_or(0), intensity.value_or(0.65f));
            }
        });
        audioTbl.set_function("playImpact", [this](sol::optional<float> intensity) {
            if (audio) {
                audio->playImpact(intensity.value_or(0.8f));
            }
        });
        audioTbl.set_function("playChime", [this]() {
            if (audio) {
                audio->playChime();
            }
        });
        audioTbl.set_function("playExplosion", [this]() {
            if (audio) {
                audio->playExplosion();
            }
        });
        audioTbl.set_function("setVolume", [this](float vol) {
            if (audio) {
                audio->setMasterVolume(vol);
            }
        });
        audioTbl.set_function("setListener", [this](float x, float y, float z, float fwdX, float fwdZ) {
            if (audio) {
                audio->setListener(x, y, z, fwdX, fwdZ);
            }
        });
        audioTbl.set_function("setSpatialEmitter", [this](
            int slot, int type, float x, float y, float z, sol::optional<float> radius, sol::optional<float> gain) {
            if (audio) {
                audio->setSpatialEmitter(slot, type, x, y, z, radius.value_or(65.0f), gain.value_or(0.65f));
            }
        });
        audioTbl.set_function("playSfx", [this](const std::string& path, sol::optional<float> vol, sol::optional<float> pitch) -> bool {
            return audio ? audio->playSfx(path, vol.value_or(0.85f), pitch.value_or(1.0f)) : false;
        });
        // Interface sounds (menu clicks): follow the audio.ui volume setting instead of audio.effects.
        audioTbl.set_function("playUi", [this](const std::string& path, sol::optional<float> vol, sol::optional<float> pitch) -> bool {
            return audio ? audio->playUi(path, vol.value_or(0.8f), pitch.value_or(1.0f)) : false;
        });
        audioTbl.set_function("playSfx3D", [this](
            const std::string& path, float x, float y, float z,
            sol::optional<float> vol, sol::optional<float> minDist, sol::optional<float> maxDist, sol::optional<float> pitch) -> bool {
            return audio ? audio->playSfx3D(
                path, x, y, z, vol.value_or(0.90f), minDist.value_or(6.0f), maxDist.value_or(85.0f), pitch.value_or(1.0f)) : false;
        });
        audioTbl.set_function("setAmbientLoop", [this](
            int slot, const std::string& path, sol::optional<float> vol,
            sol::optional<float> x, sol::optional<float> y, sol::optional<float> z, sol::optional<float> maxDist) -> bool {
            if (!audio) return false;
            const bool isSpatial = x.has_value() && y.has_value() && z.has_value();
            return audio->setAmbientLoop(
                slot, path, vol.value_or(0.55f), isSpatial,
                x.value_or(0.0f), y.value_or(0.0f), z.value_or(0.0f), maxDist.value_or(80.0f));
        });
        audioTbl.set_function("stopAmbientLoop", [this](int slot) {
            if (audio) audio->stopAmbientLoop(slot);
        });
        audioTbl.set_function("stopAllAmbientLoops", [this]() {
            if (audio) audio->stopAllAmbientLoops();
        });

        // --- ui.* namespace (Lua-driven Dear ImGui Game HUDs & Fullscreen Menus!) ---
        sol::table uiTbl = state.create_named_table("ui");
        uiTbl.set_function("getViewportSize", []() -> std::tuple<float, float> {
            const ImVec2 sz = ImGui::GetIO().DisplaySize;
            return {sz.x, sz.y};
        });
        uiTbl.set_function("beginCenteredWindow", [](const std::string& title, float w, float h) -> bool {
            const ImVec2 disp = ImGui::GetIO().DisplaySize;
            ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
            constexpr ImGuiWindowFlags flags =
                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
            return ImGui::Begin(title.c_str(), nullptr, flags);
        });
        uiTbl.set_function("beginWindow", [](
            const std::string& title, float x, float y, float w, float h, sol::optional<bool> overlay) -> bool {
            ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
            if (w > 0.0f || h > 0.0f) {
                ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
            }
            ImGuiWindowFlags flags = ImGuiWindowFlags_NoSavedSettings;
            if (overlay.value_or(true)) {
                flags |= ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse;
            }
            return ImGui::Begin(title.c_str(), nullptr, flags);
        });
        uiTbl.set_function("endWindow", []() {
            ImGui::End();
        });
        uiTbl.set_function("text", [](const std::string& msg) {
            ImGui::TextUnformatted(msg.c_str());
        });
        uiTbl.set_function("textCentered", [](const std::string& msg) {
            const float winW = ImGui::GetWindowSize().x;
            const float txtW = ImGui::CalcTextSize(msg.c_str()).x;
            ImGui::SetCursorPosX(std::max((winW - txtW) * 0.5f, 8.0f));
            ImGui::TextUnformatted(msg.c_str());
        });
        uiTbl.set_function("setFontScale", [](float scale) {
            ImGui::SetWindowFontScale(std::clamp(scale, 0.5f, 3.0f));
        });
        uiTbl.set_function("progressBar", [](float fraction, sol::optional<std::string> overlay) {
            ImGui::ProgressBar(
                std::clamp(fraction, 0.0f, 1.0f),
                ImVec2(-1.0f, 0.0f),
                overlay.has_value() ? overlay->c_str() : nullptr);
        });
        uiTbl.set_function("button", [](const std::string& label, sol::optional<float> w, sol::optional<float> h) -> bool {
            return ImGui::Button(label.c_str(), ImVec2(w.value_or(0.0f), h.value_or(0.0f)));
        });
        uiTbl.set_function("sameLine", []() {
            ImGui::SameLine();
        });
        uiTbl.set_function("spacing", []() {
            ImGui::Spacing();
        });
        uiTbl.set_function("separator", []() {
            ImGui::Separator();
        });
        // 2D Canvas Vector Drawing inside any ui.beginWindow() — ideal for Minimaps, Radars & Crosshairs!
        uiTbl.set_function("drawRect", [](
            float x, float y, float w, float h, float r, float g, float b, float a,
            sol::optional<bool> filled, sol::optional<float> rounding) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 winPos = ImGui::GetWindowPos();
            const ImVec2 p0(winPos.x + x, winPos.y + y);
            const ImVec2 p1(p0.x + w, p0.y + h);
            const ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a));
            if (filled.value_or(true)) {
                dl->AddRectFilled(p0, p1, col, rounding.value_or(0.0f));
            } else {
                dl->AddRect(p0, p1, col, rounding.value_or(0.0f), 0, 1.5f);
            }
        });
        uiTbl.set_function("drawCircle", [](
            float cx, float cy, float radius, float r, float g, float b, float a, sol::optional<bool> filled) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 winPos = ImGui::GetWindowPos();
            const ImVec2 center(winPos.x + cx, winPos.y + cy);
            const ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a));
            if (filled.value_or(true)) {
                dl->AddCircleFilled(center, radius, col);
            } else {
                dl->AddCircle(center, radius, col, 0, 1.5f);
            }
        });
        uiTbl.set_function("drawLine", [](
            float x1, float y1, float x2, float y2, float r, float g, float b, float a, sol::optional<float> thickness) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 winPos = ImGui::GetWindowPos();
            const ImVec2 p0(winPos.x + x1, winPos.y + y1);
            const ImVec2 p1(winPos.x + x2, winPos.y + y2);
            const ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a));
            dl->AddLine(p0, p1, col, thickness.value_or(1.5f));
        });
        // Full-screen, invisible, click-through layer for HUDs (crosshair, hotbar...). Draw
        // with drawRect/drawLine/drawText using screen pixels, then call ui.endWindow().
        uiTbl.set_function("beginOverlay", [](const std::string& id) -> bool {
            const ImGuiViewport* vp = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(vp->Pos, ImGuiCond_Always);
            ImGui::SetNextWindowSize(vp->Size, ImGuiCond_Always);
            const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
                                           ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                                           ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing |
                                           ImGuiWindowFlags_NoNav;
            return ImGui::Begin(id.c_str(), nullptr, flags);
        });
        // Text at a pixel position inside the current window, with colour and optional scale.
        uiTbl.set_function("drawText", [](float x, float y, const std::string& text, float r, float g, float b, float a,
                                          sol::optional<float> scale) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 winPos = ImGui::GetWindowPos();
            const float size = ImGui::GetFontSize() * std::clamp(scale.value_or(1.0f), 0.5f, 4.0f);
            dl->AddText(ImGui::GetFont(), size, ImVec2(winPos.x + x, winPos.y + y),
                        ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a)), text.c_str());
        });
        // Width and height in pixels that drawText would use for this text.
        uiTbl.set_function("measureText", [](const std::string& text, sol::optional<float> scale) -> std::tuple<float, float> {
            const float s = std::clamp(scale.value_or(1.0f), 0.5f, 4.0f);
            const ImVec2 size = ImGui::CalcTextSize(text.c_str());
            return {size.x * s, size.y * s};
        });
    }

    void snapshotWatchedFiles() {
        watchedTimestamps.clear();
        if (!fs::exists(resourcesRoot)) {
            return;
        }
        std::error_code ec;
        for (const auto& entry : fs::recursive_directory_iterator(resourcesRoot, ec)) {
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            const auto ext = entry.path().extension().string();
            const auto fname = entry.path().filename().string();
            if (ext == ".lua" || fname == "manifest.json") {
                const auto writeTime = fs::last_write_time(entry.path(), ec);
                if (!ec) {
                    watchedTimestamps[entry.path().string()] = writeTime;
                }
            }
        }
    }

    bool hasWatchedFilesChanged(std::string& changedPathOut) const {
        if (!fs::exists(resourcesRoot)) {
            return false;
        }
        std::error_code ec;
        std::size_t currentFileCount = 0;
        for (const auto& entry : fs::recursive_directory_iterator(resourcesRoot, ec)) {
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            const auto ext = entry.path().extension().string();
            const auto fname = entry.path().filename().string();
            if (ext != ".lua" && fname != "manifest.json") {
                continue;
            }
            ++currentFileCount;
            const std::string key = entry.path().string();
            const auto writeTime = fs::last_write_time(entry.path(), ec);
            if (ec) {
                continue;
            }
            const auto it = watchedTimestamps.find(key);
            if (it == watchedTimestamps.end() || it->second != writeTime) {
                changedPathOut = key;
                return true;
            }
        }
        if (currentFileCount != watchedTimestamps.size()) {
            changedPathOut = resourcesRoot.string();
            return true;
        }
        return false;
    }

    // -----------------------------------------------------------------------
    // Per-resource save data: saves/<resource folder>/<key>.dat
    // -----------------------------------------------------------------------
    static constexpr std::size_t kMaxSaveBytes = 16u * 1024u * 1024u;

    // Keeps [A-Za-z0-9_-]; warns (no silent magic) when characters had to be dropped.
    static std::string sanitizeSaveKey(const std::string& key, const std::string& resourceName, const char* api) {
        std::string safe;
        for (char c : key) {
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') {
                safe.push_back(c);
            }
        }
        if (safe.empty()) {
            std::cerr << "[SAGE][Saves] " << resourceName << ": sage." << api << "(\"" << key
                      << "\") - key must contain letters, digits, '_' or '-'\n";
        } else if (safe != key) {
            std::cerr << "[SAGE][Saves] " << resourceName << ": sage." << api << " key \"" << key
                      << "\" was stored as \"" << safe << "\" (only A-Z a-z 0-9 _ - are allowed)\n";
        }
        return safe;
    }

    fs::path savesRoot() const { return resourcesRoot.parent_path() / "saves"; }

    bool saveResourceData(const std::string& ns, const std::string& resourceName, const std::string& key, const std::string& data) {
        const std::string safeKey = sanitizeSaveKey(key, resourceName, "saveData");
        if (safeKey.empty()) return false;
        if (data.size() > kMaxSaveBytes) {
            std::cerr << "[SAGE][Saves] " << resourceName << ": sage.saveData(\"" << safeKey << "\") refused: "
                      << data.size() << " bytes exceeds the 16 MB per-key limit\n";
            return false;
        }
        const fs::path dir = savesRoot() / ns;
        std::error_code ec;
        fs::create_directories(dir, ec);
        const fs::path finalPath = dir / (safeKey + ".dat");
        const fs::path tmpPath = dir / (safeKey + ".dat.tmp");
        {
            // Write to a temp file first, then swap it in: a crash or power loss mid-write
            // leaves the previous save intact instead of a half-written, corrupt one.
            std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) {
                std::cerr << "[SAGE][Saves] " << resourceName << ": cannot write " << tmpPath.string() << "\n";
                return false;
            }
            out.write(data.data(), static_cast<std::streamsize>(data.size()));
            if (!out.good()) {
                std::cerr << "[SAGE][Saves] " << resourceName << ": write failed for " << tmpPath.string() << "\n";
                return false;
            }
        }
        fs::rename(tmpPath, finalPath, ec);
        if (ec) {
            std::cerr << "[SAGE][Saves] " << resourceName << ": could not replace " << finalPath.string()
                      << ": " << ec.message() << "\n";
            fs::remove(tmpPath, ec);
            return false;
        }
        return true;
    }

    std::string loadResourceData(const std::string& ns, const std::string& resourceName, const std::string& key) {
        const std::string safeKey = sanitizeSaveKey(key, resourceName, "loadData");
        if (safeKey.empty()) return "";
        const fs::path filePath = savesRoot() / ns / (safeKey + ".dat");
        std::error_code ec;
        const fs::path legacy = savesRoot() / (safeKey + ".dat");
        const bool hasNew = fs::exists(filePath, ec);
        const bool hasLegacy = fs::exists(legacy, ec);
        // Migrate from the old shared layout (saves/<key>.dat) when there is no per-resource
        // file yet, OR when the old file is NEWER (an older engine build saved again after a
        // migration, e.g. while switching builds) so that progress is never silently lost.
        bool migrate = hasLegacy && !hasNew;
        if (hasLegacy && hasNew) {
            std::error_code e1, e2;
            const auto legacyTime = fs::last_write_time(legacy, e1);
            const auto newTime = fs::last_write_time(filePath, e2);
            migrate = !e1 && !e2 && legacyTime > newTime;
        }
        if (migrate) {
            // The old file is then renamed to .migrated (kept as a backup) so no other resource
            // can claim it later.
            {
                std::ifstream legacyIn(legacy, std::ios::binary);
                const std::string legacyData((std::istreambuf_iterator<char>(legacyIn)), std::istreambuf_iterator<char>());
                legacyIn.close();
                if (saveResourceData(ns, resourceName, safeKey, legacyData)) {
                    fs::path backup = legacy;
                    backup += ".migrated";
                    fs::rename(legacy, backup, ec);
                    std::cout << "[SAGE][Saves] Migrated " << legacy.string() << " -> " << filePath.string()
                              << " (old file kept as " << backup.filename().string() << ")\n";
                    return legacyData;
                }
            }
            if (!hasNew) return "";
            // Migration failed but a per-resource save exists: fall back to it.
        } else if (!hasNew) {
            return "";
        }
        std::ifstream in(filePath, std::ios::binary);
        if (!in.is_open()) return "";
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }

    bool deleteResourceData(const std::string& ns, const std::string& resourceName, const std::string& key) {
        const std::string safeKey = sanitizeSaveKey(key, resourceName, "deleteData");
        if (safeKey.empty()) return false;
        std::error_code ec;
        return fs::remove(savesRoot() / ns / (safeKey + ".dat"), ec);
    }

    // A resource can declare its own settings and input actions in JSON files named in its
    // manifest ("settings": "settings.json", "input": "input.json"); see docs/settings_and_input.md.
    void loadResourceSettingsAndInput(const nlohmann::json& manifest, const fs::path& resourceDir, const fs::path& manifestPath) {
        const auto readText = [&](const char* key, std::string& text, fs::path& file) -> bool {
            if (!manifest.contains(key)) return false;
            if (!manifest[key].is_string()) {
                std::cerr << "[SAGE][Lua] " << manifestPath.string() << ": \"" << key << "\" must be a file name\n";
                return false;
            }
            file = resourceDir / manifest[key].get<std::string>();
            std::ifstream in(file, std::ios::binary);
            if (!in) {
                std::cerr << "[SAGE][Lua] " << manifestPath.string() << ": " << key << " file not found: " << file.string() << "\n";
                return false;
            }
            text.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            return true;
        };
        std::string text;
        fs::path file;
        std::string error;
        if (settings && readText("settings", text, file) && !settings->declareFromJson(text, file.string(), error)) {
            std::cerr << "[SAGE][Settings] " << error << "\n";
        }
        if (localization && manifest.contains("lang")) {
            if (!manifest["lang"].is_string()) {
                std::cerr << "[SAGE][Lua] " << manifestPath.string() << ": \"lang\" must be a folder name\n";
            } else {
                const fs::path folder = resourceDir / manifest["lang"].get<std::string>();
                if (!fs::is_directory(folder)) {
                    std::cerr << "[SAGE][Lua] " << manifestPath.string() << ": lang folder not found: " << folder.string() << "\n";
                } else if (localization->addFolder(folder) > 0 && settings) {
                    declareLanguageSetting(*settings, *localization); // The game may add languages
                    localization->setLanguage(settings->getString("accessibility.language", "en"));
                }
            }
        }
        if (actions && readText("input", text, file)) {
            if (actions->declareFromJson(text, file.string(), error)) {
                if (settings) actions->loadOverrides(settings->section("bindings")); // Player's rebinds
            } else {
                std::cerr << "[SAGE][Input] " << error << "\n";
            }
        }
    }

    // Gives a resource its own `sage` table: save functions bound to its save folder, and
    // everything else (sage.log, sage.getTime, ...) inherited from the shared table.
    void bindResourceSaves(LoadedResource& res, const fs::path& resourceDir) {
        std::string ns;
        for (char c : resourceDir.filename().string()) {
            ns.push_back((std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') ? c : '_');
        }
        if (ns.empty()) ns = "_unnamed";

        sol::table resSage = lua->create_table();
        sol::table meta = lua->create_table();
        meta["__index"] = (*lua)["sage"];
        resSage[sol::metatable_key] = meta;

        const std::string resName = res.name;
        resSage.set_function("saveData", [this, ns, resName](const std::string& key, const std::string& data) -> bool {
            return saveResourceData(ns, resName, key, data);
        });
        resSage.set_function("loadData", [this, ns, resName](const std::string& key) -> std::string {
            return loadResourceData(ns, resName, key);
        });
        resSage.set_function("deleteData", [this, ns, resName](const std::string& key) -> bool {
            return deleteResourceData(ns, resName, key);
        });
        res.env["sage"] = resSage;
    }

    void callShutdownHooks() {
        for (auto& res : resources) {
            if (res.active && res.onShutdown.valid()) {
                WatchdogScope watchdog(kCallbackBudget);
                sol::protected_function_result result = res.onShutdown();
                if (!result.valid()) {
                    const sol::error err = result;
                    std::cerr << "[SAGE][Lua] Error in " << res.name << "::onShutdown(): "
                              << err.what() << "\n";
                }
            }
        }
        resources.clear();
    }

    bool loadSingleResource(const fs::path& resourceDir, bool forceEnabled = false) {
        const fs::path manifestPath = resourceDir / "manifest.json";
        if (!fs::exists(manifestPath)) {
            return false;
        }

        std::ifstream manifestFile(manifestPath);
        if (!manifestFile.is_open()) {
            std::cerr << "[SAGE][Lua] Could not open manifest: " << manifestPath.string() << "\n";
            return false;
        }

        nlohmann::json manifest;
        try {
            manifestFile >> manifest;
        } catch (const nlohmann::json::exception& ex) {
            std::cerr << "[SAGE][Lua] Invalid JSON in " << manifestPath.string()
                      << ": " << ex.what() << "\n";
            return false;
        }

        const bool enabled = manifest.value("enabled", true);
        const std::string name = manifest.value("name", resourceDir.filename().string());
        if (!forceEnabled && !enabled) {
            std::cout << "[SAGE][Lua] Skipping disabled resource: " << name << "\n";
            return false;
        }

        LoadedResource res;
        res.name = name;
        res.version = manifest.value("version", "0.0.0");
        res.author = manifest.value("author", "Unknown");
        res.rootDir = resourceDir;
        res.env = sol::environment(*lua, sol::create, lua->globals());
        bindResourceSaves(res, resourceDir);
        loadResourceSettingsAndInput(manifest, resourceDir, manifestPath);

        if (!manifest.contains("scripts") || !manifest["scripts"].is_array()) {
            std::cerr << "[SAGE][Lua] Manifest " << manifestPath.string()
                      << " is missing a \"scripts\" array.\n";
            return false;
        }

        for (const auto& scriptItem : manifest["scripts"]) {
            if (!scriptItem.is_string()) {
                continue;
            }
            const fs::path scriptPath = resourceDir / scriptItem.get<std::string>();
            if (!fs::exists(scriptPath)) {
                std::cerr << "[SAGE][Lua] Script not found in resource \"" << res.name
                          << "\": " << scriptPath.string() << "\n";
                return false;
            }

            WatchdogScope watchdog(kLoadBudget);
            sol::protected_function_result execResult = lua->safe_script_file(
                scriptPath.string(),
                res.env,
                sol::script_pass_on_error);

            if (!execResult.valid()) {
                const sol::error err = execResult;
                std::cerr << "[SAGE][Lua] Failed to load script " << scriptPath.string()
                          << ":\n  " << err.what() << "\n";
                return false;
            }
        }

        res.onStart = res.env["onStart"];
        res.onTick = res.env["onTick"];
        res.onRenderUI = res.env["onRenderUI"];
        res.onShutdown = res.env["onShutdown"];
        res.active = true;

        std::cout << "[SAGE][Lua] Loaded resource \"" << res.name << "\" v" << res.version
                  << " by " << res.author << "\n";

        if (res.onStart.valid()) {
            WatchdogScope watchdog(kLoadBudget);
            sol::protected_function_result startResult = res.onStart();
            if (!startResult.valid()) {
                const sol::error err = startResult;
                std::cerr << "[SAGE][Lua] Runtime error in " << res.name << "::onStart():\n  "
                          << err.what() << "\n";
                res.active = false;
                return false;
            }
        }

        resources.push_back(std::move(res));
        return true;
    }
};

LuaEngine::LuaEngine()
    : m_impl(std::make_unique<Impl>()) {}

LuaEngine::~LuaEngine() {
    shutdown();
}

bool LuaEngine::initialize(
    const fs::path& resourcesRoot,
    World& world,
    PhysicsWorld& physics,
    AudioEngine& audio,
    const InputState& input,
    LuaHostCallbacks callbacks) {
    m_impl->resourcesRoot = resourcesRoot;
    m_impl->world = &world;
    m_impl->physics = &physics;
    m_impl->audio = &audio;
    m_impl->input = &input;
    m_impl->callbacks = std::move(callbacks);

    return reloadAll();
}

void LuaEngine::setGameUI(GameUI* ui) { m_impl->gameUi = ui; }

void LuaEngine::setWorldsFolder(const fs::path& folder) { m_impl->worlds.root = folder; }

void LuaEngine::setLocalization(Localization* localization, const fs::path& engineLangFolder) {
    m_impl->localization = localization;
    m_impl->engineLangFolder = engineLangFolder;
}

void LuaEngine::setSettings(Settings* settings, InputActions* actions) {
    m_impl->settings = settings;
    m_impl->actions = actions;
}

void LuaEngine::setResourceFilter(const std::string& onlyResourceName) {
    m_impl->onlyResourceFilter = onlyResourceName;
}

bool LuaEngine::reloadAll() {
    m_impl->callShutdownHooks();
    if (m_impl->audio) {
        m_impl->audio->stopAllAmbientLoops();
        m_impl->audio->clearSpatialEmitters();
    }
    if (m_impl->physics) {
        m_impl->physics->clearBodies();
    }
    if (m_impl->world) {
        m_impl->world->clear();
    }

    if (m_impl->callbacks.beforeResourcesStart) {
        m_impl->callbacks.beforeResourcesStart();
    }
    if (m_impl->localization) {
        // Start from the engine's strings; resources add theirs as they load (so an edited
        // or deleted translation file takes effect on reload).
        m_impl->localization->clear();
        m_impl->localization->addFolder(m_impl->engineLangFolder);
        if (m_impl->settings) {
            declareLanguageSetting(*m_impl->settings, *m_impl->localization);
            m_impl->localization->setLanguage(m_impl->settings->getString("accessibility.language", "en"));
        }
    }

    m_impl->lua = std::make_unique<sol::state>();
    m_impl->lua->open_libraries(
        sol::lib::base,
        sol::lib::math,
        sol::lib::string,
        sol::lib::table,
        sol::lib::utf8);
    applySandbox(*m_impl->lua);

    m_impl->bindSageApi(*m_impl->lua);

    if (!fs::exists(m_impl->resourcesRoot)) {
        std::cerr << "[SAGE][Lua] Resources directory not found: "
                  << m_impl->resourcesRoot.string() << "\n";
        m_impl->snapshotWatchedFiles();
        return false;
    }

    std::vector<fs::path> resourceDirs;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(m_impl->resourcesRoot, ec)) {
        if (entry.is_directory(ec) && fs::exists(entry.path() / "manifest.json", ec)) {
            resourceDirs.push_back(entry.path());
        }
    }
    std::sort(resourceDirs.begin(), resourceDirs.end());

    for (const auto& dir : resourceDirs) {
        if (!m_impl->onlyResourceFilter.empty()) {
            if (dir.filename().string() != m_impl->onlyResourceFilter) {
                continue;
            }
            m_impl->loadSingleResource(dir, true);
        } else {
            m_impl->loadSingleResource(dir, false);
        }
    }

    m_impl->snapshotWatchedFiles();
    ++m_impl->reloadCount;

    std::cout << "[SAGE][Lua] Active resources: " << m_impl->resources.size()
              << " | Entities: " << (m_impl->world ? m_impl->world->entityCount() : 0)
              << " | Jolt bodies: " << (m_impl->physics ? m_impl->physics->bodyCount() : 0)
              << "\n";
    return true;
}

void LuaEngine::tick(double dt) {
    for (auto& res : m_impl->resources) {
        if (!res.active || !res.onTick.valid()) {
            continue;
        }
        WatchdogScope watchdog(kCallbackBudget);
        sol::protected_function_result result = res.onTick(dt);
        if (!result.valid()) {
            const sol::error err = result;
            std::cerr << "[SAGE][Lua] Runtime error in " << res.name << "::onTick(dt):\n  "
                      << err.what() << "\n"
                      << "[SAGE][Lua] Resource \"" << res.name
                      << "\" paused — fix the script and save (or press F5) to recover live!\n";
            res.active = false;
        }
    }
}

void LuaEngine::renderUI() {
    for (auto& res : m_impl->resources) {
        if (!res.active || !res.onRenderUI.valid()) {
            continue;
        }
        WatchdogScope watchdog(kCallbackBudget);
        sol::protected_function_result result = res.onRenderUI();
        if (!result.valid()) {
            const sol::error err = result;
            std::cerr << "[SAGE][Lua] Runtime error in " << res.name << "::onRenderUI():\n  "
                      << err.what() << "\n";
            res.active = false;
        }
    }
}

bool LuaEngine::runSnippet(const std::string& code, std::string& output, const std::string& resource) {
    output.clear();
    if (!m_impl->lua) {
        output = "Lua is not running";
        return false;
    }
    sol::state& lua = *m_impl->lua;
    // New variables go into a throwaway table; reads fall back to the resource's globals
    // (or the shared globals), so existing game tables can be inspected and modified.
    sol::table fallback = lua.globals();
    if (!resource.empty()) {
        const LoadedResource* found = nullptr;
        std::string names;
        for (const LoadedResource& r : m_impl->resources) {
            if (r.name == resource && r.active) found = &r;
            if (r.active) names += (names.empty() ? "" : ", ") + r.name;
        }
        if (!found) {
            output = "no running resource named '" + resource + "' (running: " + (names.empty() ? "none" : names) + ")";
            return false;
        }
        fallback = found->env;
    }
    sol::environment env(lua, sol::create, fallback);

    // Capture print() output instead of writing it to the console only.
    std::string printed;
    env.set_function("print", [&printed, &lua](sol::variadic_args args) {
        sol::protected_function toString = lua["tostring"];
        bool first = true;
        for (auto arg : args) {
            if (!first) printed += "\t";
            first = false;
            sol::protected_function_result r = toString(arg);
            printed += r.valid() ? r.get<std::string>() : std::string("?");
        }
        printed += "\n";
    });

    // REPL-style: try it as an expression first ("return <code>"), then as statements.
    sol::load_result chunk = lua.load("return " + code, "=remote", sol::load_mode::text);
    if (!chunk.valid()) {
        chunk = lua.load(code, "=remote", sol::load_mode::text);
    }
    if (!chunk.valid()) {
        const sol::error err = chunk;
        output = std::string("compile error: ") + err.what();
        return false;
    }
    sol::protected_function fn = chunk;
    env.set_on(fn);

    WatchdogScope watchdog(kCallbackBudget);
    sol::protected_function_result result = fn();
    if (!result.valid()) {
        const sol::error err = result;
        output = printed + "error: " + err.what();
        return false;
    }
    std::string values;
    sol::protected_function toString = lua["tostring"];
    for (int i = 0; i < result.return_count(); ++i) {
        sol::protected_function_result r = toString(result.get<sol::object>(i));
        if (!values.empty()) values += "\t";
        values += r.valid() ? r.get<std::string>() : std::string("?");
    }
    output = printed + values;
    return true;
}

bool LuaEngine::checkHotReload() {
    std::string changedPath;
    if (m_impl->hasWatchedFilesChanged(changedPath)) {
        std::cout << "\n[SAGE][HotReload] Change detected in: " << changedPath << "\n";
        reloadAll();
        return true;
    }
    return false;
}

void LuaEngine::shutdown() {
    if (!m_impl) {
        return;
    }
    m_impl->callShutdownHooks();
    m_impl->lua.reset();
}

std::size_t LuaEngine::activeResourceCount() const {
    return m_impl->resources.size();
}

std::size_t LuaEngine::reloadCount() const {
    return m_impl->reloadCount;
}

const fs::path& LuaEngine::resourcesRoot() const {
    return m_impl->resourcesRoot;
}

} // namespace sage
