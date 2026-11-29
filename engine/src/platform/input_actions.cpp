#include "sage/platform/input_actions.h"

#include <algorithm>
#include <cctype>

namespace sage {

using json = nlohmann::json;

std::string keyName(Key key) {
    const auto k = static_cast<std::size_t>(key);
    if (key >= Key::A && key <= Key::Z) return std::string(1, static_cast<char>('A' + (k - static_cast<std::size_t>(Key::A))));
    if (key >= Key::Num0 && key <= Key::Num9) return std::string(1, static_cast<char>('0' + (k - static_cast<std::size_t>(Key::Num0))));
    if (key >= Key::F1 && key <= Key::F12) return "F" + std::to_string(k - static_cast<std::size_t>(Key::F1) + 1);
    switch (key) {
    case Key::Up: return "Up";
    case Key::Down: return "Down";
    case Key::Left: return "Left";
    case Key::Right: return "Right";
    case Key::Space: return "Space";
    case Key::Escape: return "Escape";
    case Key::Enter: return "Enter";
    case Key::Tab: return "Tab";
    case Key::LeftShift: return "LeftShift";
    case Key::RightShift: return "RightShift";
    case Key::LeftControl: return "LeftControl";
    case Key::RightControl: return "RightControl";
    default: return "";
    }
}

std::string InputBinding::name() const {
    if (device == Device::Key) return keyName(key);
    if (device == Device::Pad) return std::string("Pad") + padButtonName(pad);
    if (device == Device::Mouse) {
        switch (button) {
        case MouseButton::Left: return "MouseLeft";
        case MouseButton::Right: return "MouseRight";
        case MouseButton::Middle: return "MouseMiddle";
        default: return "";
        }
    }
    return "";
}

InputBinding InputBinding::parse(const std::string& name) {
    InputBinding b;
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "mouseleft") { b.device = Device::Mouse; b.button = MouseButton::Left; return b; }
    if (lower == "mouseright") { b.device = Device::Mouse; b.button = MouseButton::Right; return b; }
    if (lower == "mousemiddle") { b.device = Device::Mouse; b.button = MouseButton::Middle; return b; }
    if (lower.rfind("pad", 0) == 0) {
        const PadButton p = padButtonFromName(name.substr(3));
        if (p != PadButton::Count) {
            b.device = Device::Pad;
            b.pad = p;
        }
        return b;
    }
    const Key k = keyFromName(name);
    if (k != Key::Unknown) {
        b.device = Device::Key;
        b.key = k;
    }
    return b;
}

void InputActions::declare(const std::string& name, const std::string& label, const std::string& category,
                           const std::vector<std::string>& defaultBindings) {
    Action a;
    a.name = name;
    a.label = label.empty() ? name : label;
    a.category = category.empty() ? "General" : category;
    for (int i = 0; i < kSlots && i < static_cast<int>(defaultBindings.size()); ++i) {
        a.defaults[static_cast<std::size_t>(i)] = InputBinding::parse(defaultBindings[static_cast<std::size_t>(i)]);
    }
    // A gamepad binding listed among the keyboard ones moves to the gamepad slot.
    for (int i = 0; i < kGamepadSlot; ++i) {
        auto& b = a.defaults[static_cast<std::size_t>(i)];
        if (b.device == InputBinding::Device::Pad) {
            if (!a.defaults[kGamepadSlot].isSet()) a.defaults[kGamepadSlot] = b;
            b = {};
        }
    }
    a.bindings = a.defaults;
    if (Action* existing = findMutable(name)) {
        *existing = std::move(a);
    } else {
        m_actions.push_back(std::move(a));
    }
}

bool InputActions::declareFromJson(const std::string& jsonText, const std::string& sourceName, std::string& error) {
    const json root = json::parse(jsonText, nullptr, false);
    if (root.is_discarded() || !root.is_object() || !root.contains("actions") || !root["actions"].is_array()) {
        error = sourceName + ": expected { \"actions\": [ ... ] }";
        return false;
    }
    std::size_t i = 0;
    for (const json& a : root["actions"]) {
        const std::string where = sourceName + ": actions[" + std::to_string(i++) + "]";
        if (!a.is_object() || !a.contains("name") || !a["name"].is_string()) {
            error = where + ": every action needs a \"name\"";
            return false;
        }
        std::vector<std::string> bindings;
        if (a.contains("bindings")) {
            if (!a["bindings"].is_array()) {
                error = where + ".bindings: expected an array like [\"W\", \"Up\"]";
                return false;
            }
            for (const json& b : a["bindings"]) {
                const std::string s = b.is_string() ? b.get<std::string>() : "";
                if (!s.empty() && !InputBinding::parse(s).isSet()) {
                    error = where + ".bindings: unknown key or button \"" + s + "\"";
                    return false;
                }
                bindings.push_back(s);
            }
        }
        while (bindings.size() < static_cast<std::size_t>(kGamepadSlot)) bindings.push_back("");
        if (bindings.size() > static_cast<std::size_t>(kGamepadSlot)) bindings.resize(kGamepadSlot);
        if (a.contains("gamepad")) {
            const std::string g = a["gamepad"].is_string() ? a["gamepad"].get<std::string>() : "";
            const InputBinding gb = InputBinding::parse(g);
            if (!g.empty() && gb.device != InputBinding::Device::Pad) {
                error = where + ".gamepad: unknown gamepad button \"" + g + "\" (e.g. PadA, PadRightTrigger, PadLeftStickUp)";
                return false;
            }
            bindings.push_back(g);
        }
        declare(a["name"].get<std::string>(), a.value("label", std::string()), a.value("category", std::string()), bindings);
    }
    return true;
}

const InputActions::Action* InputActions::find(const std::string& name) const {
    for (const Action& a : m_actions)
        if (a.name == name) return &a;
    return nullptr;
}

InputActions::Action* InputActions::findMutable(const std::string& name) {
    for (Action& a : m_actions)
        if (a.name == name) return &a;
    return nullptr;
}

namespace {
bool bindingDown(const InputBinding& b, const InputState& in) {
    if (b.device == InputBinding::Device::Pad) return in.isPadDown(b.pad);
    if (b.device == InputBinding::Device::Key) return in.isKeyDown(b.key);
    if (b.device == InputBinding::Device::Mouse) return in.isMouseButtonDown(b.button);
    return false;
}
bool bindingPressed(const InputBinding& b, const InputState& in) {
    if (b.device == InputBinding::Device::Pad) return in.wasPadPressedThisTick(b.pad);
    if (b.device == InputBinding::Device::Key) return in.wasKeyPressedThisTick(b.key);
    if (b.device == InputBinding::Device::Mouse) return in.wasMouseButtonPressedThisTick(b.button);
    return false;
}
} // namespace

bool InputActions::isDown(const std::string& name, const InputState& in) const {
    const Action* a = find(name);
    if (!a || isCapturing()) return false;
    for (const InputBinding& b : a->bindings)
        if (bindingDown(b, in)) return true;
    return false;
}

bool InputActions::wasPressed(const std::string& name, const InputState& in) const {
    const Action* a = find(name);
    if (!a || isCapturing()) return false;
    for (const InputBinding& b : a->bindings)
        if (bindingPressed(b, in)) return true;
    return false;
}

bool InputActions::wasReleased(const std::string& name, const InputState& in) const {
    const Action* a = find(name);
    if (!a || isCapturing()) return false;
    for (const InputBinding& b : a->bindings)
        if (b.device == InputBinding::Device::Key && in.wasKeyReleasedThisTick(b.key)) return true;
    return false;
}

bool InputActions::bind(const std::string& name, int slot, const InputBinding& binding) {
    Action* a = findMutable(name);
    if (!a || slot < 0 || slot >= kSlots) return false;
    // The same binding twice on one action is pointless: clear the other slot.
    for (int i = 0; i < kSlots; ++i)
        if (i != slot && a->bindings[static_cast<std::size_t>(i)] == binding) a->bindings[static_cast<std::size_t>(i)] = {};
    a->bindings[static_cast<std::size_t>(slot)] = binding;
    return true;
}

void InputActions::resetToDefaults(const std::string& name) {
    for (Action& a : m_actions)
        if (name.empty() || a.name == name) a.bindings = a.defaults;
}

std::vector<std::string> InputActions::conflicts(const std::string& name, const InputBinding& binding) const {
    std::vector<std::string> out;
    const Action* self = find(name);
    if (!binding.isSet()) return out;
    for (const Action& a : m_actions) {
        if (a.name == name || (self && a.category != self->category)) continue;
        for (const InputBinding& b : a.bindings)
            if (b == binding) {
                out.push_back(a.name);
                break;
            }
    }
    return out;
}

void InputActions::startCapture(const std::string& name, int slot) {
    if (!find(name) || slot < 0 || slot >= kSlots) return;
    m_captureAction = name;
    m_captureSlot = slot;
}

void InputActions::cancelCapture() { m_captureAction.clear(); }

bool InputActions::updateCapture(const InputState& in) {
    if (!isCapturing()) return false;
    if (in.wasKeyPressedThisTick(Key::Escape)) {
        cancelCapture();
        return false;
    }
    InputBinding got;
    if (m_captureSlot == kGamepadSlot) {
        if (in.wasPadPressedThisTick(PadButton::Back)) { // Back cancels a gamepad capture
            cancelCapture();
            return false;
        }
        for (std::size_t p = 0; p < static_cast<std::size_t>(PadButton::Count); ++p) {
            if (in.wasPadPressedThisTick(static_cast<PadButton>(p))) {
                got.device = InputBinding::Device::Pad;
                got.pad = static_cast<PadButton>(p);
                break;
            }
        }
        if (!got.isSet()) return false;
        bind(m_captureAction, m_captureSlot, got);
        cancelCapture();
        return true;
    }
    for (std::size_t k = 1; k < static_cast<std::size_t>(Key::Count); ++k) {
        if (in.wasKeyPressedThisTick(static_cast<Key>(k))) {
            got.device = InputBinding::Device::Key;
            got.key = static_cast<Key>(k);
            break;
        }
    }
    if (!got.isSet()) {
        for (MouseButton b : {MouseButton::Left, MouseButton::Right, MouseButton::Middle}) {
            if (in.wasMouseButtonPressedThisTick(b)) {
                got.device = InputBinding::Device::Mouse;
                got.button = b;
                break;
            }
        }
    }
    if (!got.isSet()) return false;
    bind(m_captureAction, m_captureSlot, got);
    cancelCapture();
    return true;
}

json InputActions::saveOverrides() const {
    json out = json::object();
    for (const Action& a : m_actions) {
        if (a.bindings == a.defaults) continue;
        json list = json::array();
        for (const InputBinding& b : a.bindings) list.push_back(b.name());
        out[a.name] = list;
    }
    return out;
}

void InputActions::loadOverrides(const json& data) {
    if (!data.is_object()) return;
    for (const auto& [name, list] : data.items()) {
        Action* a = findMutable(name);
        if (!a || !list.is_array()) continue;
        for (int i = 0; i < kSlots; ++i) {
            const std::size_t si = static_cast<std::size_t>(i);
            // Saves from older versions may have fewer slots: missing ones keep their default.
            if (si >= list.size()) a->bindings[si] = a->defaults[si];
            else a->bindings[si] = list[si].is_string() ? InputBinding::parse(list[si].get<std::string>()) : InputBinding{};
        }
    }
}

} // namespace sage
