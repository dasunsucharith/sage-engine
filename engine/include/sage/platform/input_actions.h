#pragma once

// InputActions: gameplay asks about ACTIONS ("jump", "attack"), not keys, so players can
// rebind every control (ADR 0007, docs/settings_and_input.md).
//
//  * A game declares its actions with default bindings in JSON (the "input" file named in
//    its manifest):  { "actions": [ { "name": "jump", "label": "Jump", "category": "Movement",
//                                     "bindings": ["Space"] } ] }
//  * Binding names are key names as in input.isKeyDown ("W", "Space", "LeftShift", "F3",
//    "1"), mouse buttons "MouseLeft", "MouseRight", "MouseMiddle", or gamepad buttons
//    "PadA", "PadStart", "PadRightTrigger", "PadLeftStickUp"... (see PadButton).
//  * Each action has two keyboard/mouse slots (primary, secondary) and one GAMEPAD slot
//    ("gamepad": "PadA" in JSON; slot index 2). The player's changes are stored in
//    settings.json (section "bindings"); defaults are never written.
//  * Rebinding: startCapture(action, slot) makes the NEXT key/button press the new binding.
//    A binding used by another action in the same category is reported as a conflict.
// Headless (tests/test_input_actions.cpp).

#include "sage/platform/input.h"

#include <nlohmann/json.hpp>

#include <array>
#include <string>
#include <vector>

namespace sage {

struct InputBinding {
    enum class Device : std::uint8_t { None, Key, Mouse, Pad };
    Device device = Device::None;
    Key key = Key::Unknown;
    MouseButton button = MouseButton::Left;
    PadButton pad = PadButton::A;

    bool isSet() const { return device != Device::None; }
    bool operator==(const InputBinding& o) const {
        return device == o.device && (device != Device::Key || key == o.key) && (device != Device::Mouse || button == o.button) &&
               (device != Device::Pad || pad == o.pad);
    }
    // "W", "MouseRight" ... (empty for none). parse() returns an unset binding if unknown.
    std::string name() const;
    static InputBinding parse(const std::string& name);
};

class InputActions {
public:
    static constexpr int kSlots = 3;      // 0, 1 = keyboard/mouse; 2 = gamepad
    static constexpr int kGamepadSlot = 2;

    struct Action {
        std::string name;
        std::string label;
        std::string category;
        std::array<InputBinding, kSlots> defaults{};
        std::array<InputBinding, kSlots> bindings{};
    };

    // Declares actions from JSON. Returns false with `error` (file + JSON path) on bad input.
    bool declareFromJson(const std::string& jsonText, const std::string& sourceName, std::string& error);
    void declare(const std::string& name, const std::string& label, const std::string& category,
                 const std::vector<std::string>& defaultBindings);
    const std::vector<Action>& actions() const { return m_actions; }
    const Action* find(const std::string& name) const;
    bool has(const std::string& name) const { return find(name) != nullptr; }

    // --- Queries (per fixed tick, like the input.* Lua functions) ---
    bool isDown(const std::string& name, const InputState& in) const;
    bool wasPressed(const std::string& name, const InputState& in) const;
    bool wasReleased(const std::string& name, const InputState& in) const;

    // --- Rebinding ---
    bool bind(const std::string& name, int slot, const InputBinding& binding);
    void resetToDefaults(const std::string& name = ""); // "" = all actions
    // Other actions in the same category that already use this binding.
    std::vector<std::string> conflicts(const std::string& name, const InputBinding& binding) const;
    void startCapture(const std::string& name, int slot);
    void cancelCapture();
    bool isCapturing() const { return !m_captureAction.empty(); }
    const std::string& captureAction() const { return m_captureAction; }
    // Call once per tick: if capturing and a key/button was pressed, binds it and returns true.
    // Escape cancels the capture (it stays reserved for menus).
    bool updateCapture(const InputState& in);

    // --- Persistence (settings.json "bindings" section) ---
    nlohmann::json saveOverrides() const;          // { "jump": ["Space", ""] } for changed actions only
    void loadOverrides(const nlohmann::json& data); // Ignores unknown actions and bad names

private:
    Action* findMutable(const std::string& name);

    std::vector<Action> m_actions;
    std::string m_captureAction;
    int m_captureSlot = 0;
};

// Reverse of keyFromName(): "W", "Space", "F3", "1"...
std::string keyName(Key key);

} // namespace sage
