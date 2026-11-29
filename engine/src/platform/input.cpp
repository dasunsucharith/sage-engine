#include "sage/platform/input.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <string>

namespace sage {

namespace {

std::string toLowerCopy(std::string_view input) {
    std::string out(input);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return out;
}

} // namespace

Key keyFromName(std::string_view name) {
    const std::string lower = toLowerCopy(name);
    if (lower.size() == 1 && lower[0] >= 'a' && lower[0] <= 'z') {
        const auto offset = static_cast<std::size_t>(lower[0] - 'a');
        return static_cast<Key>(static_cast<std::size_t>(Key::A) + offset);
    }

    if (lower.size() == 1 && lower[0] >= '0' && lower[0] <= '9') {
        const auto offset = static_cast<std::size_t>(lower[0] - '0');
        return static_cast<Key>(static_cast<std::size_t>(Key::Num0) + offset);
    }

    if (lower == "up") return Key::Up;
    if (lower == "down") return Key::Down;
    if (lower == "left") return Key::Left;
    if (lower == "right") return Key::Right;
    if (lower == "space") return Key::Space;
    if (lower == "escape" || lower == "esc") return Key::Escape;
    if (lower == "enter" || lower == "return") return Key::Enter;
    if (lower == "tab") return Key::Tab;
    if (lower == "lshift" || lower == "leftshift" || lower == "shift") return Key::LeftShift;
    if (lower == "rshift" || lower == "rightshift") return Key::RightShift;
    if (lower == "lctrl" || lower == "leftcontrol" || lower == "ctrl") return Key::LeftControl;
    if (lower == "rctrl" || lower == "rightcontrol") return Key::RightControl;

    if (lower == "f1") return Key::F1;
    if (lower == "f2") return Key::F2;
    if (lower == "f3") return Key::F3;
    if (lower == "f4") return Key::F4;
    if (lower == "f5") return Key::F5;
    if (lower == "f6") return Key::F6;
    if (lower == "f7") return Key::F7;
    if (lower == "f8") return Key::F8;
    if (lower == "f9") return Key::F9;
    if (lower == "f10") return Key::F10;
    if (lower == "f11") return Key::F11;
    if (lower == "f12") return Key::F12;

    return Key::Unknown;
}

namespace {
constexpr const char* kPadNames[] = {
    "A", "B", "X", "Y", "Back", "Start", "LeftStick", "RightStick", "LeftShoulder", "RightShoulder",
    "DpadUp", "DpadDown", "DpadLeft", "DpadRight", "LeftTrigger", "RightTrigger",
    "LeftStickUp", "LeftStickDown", "LeftStickLeft", "LeftStickRight",
    "RightStickUp", "RightStickDown", "RightStickLeft", "RightStickRight"};
constexpr const char* kAxisNames[] = {"LeftX", "LeftY", "RightX", "RightY", "LeftTrigger", "RightTrigger"};
} // namespace

PadButton padButtonFromName(std::string_view name) {
    const std::string lower = toLowerCopy(name);
    for (std::size_t i = 0; i < static_cast<std::size_t>(PadButton::Count); ++i) {
        if (toLowerCopy(kPadNames[i]) == lower) return static_cast<PadButton>(i);
    }
    return PadButton::Count;
}

const char* padButtonName(PadButton button) {
    const auto i = static_cast<std::size_t>(button);
    return i < static_cast<std::size_t>(PadButton::Count) ? kPadNames[i] : "";
}

PadAxis padAxisFromName(std::string_view name) {
    const std::string lower = toLowerCopy(name);
    for (std::size_t i = 0; i < static_cast<std::size_t>(PadAxis::Count); ++i) {
        if (toLowerCopy(kAxisNames[i]) == lower) return static_cast<PadAxis>(i);
    }
    return PadAxis::Count;
}

void InputState::setGamepadConnected(bool connected) {
    m_padConnected = connected;
    if (!connected) {
        m_padDown.fill(false);
        m_padAxes.fill(0.0f);
    }
}

void InputState::setPadButton(PadButton button, bool isDown) {
    const auto i = static_cast<std::size_t>(button);
    if (i >= kPadButtonCount) return;
    if (isDown && !m_padDown[i]) m_padTickPressed[i] = true;
    m_padDown[i] = isDown;
}

void InputState::setPadAxis(PadAxis axis, float value) {
    const auto i = static_cast<std::size_t>(axis);
    if (i >= kPadAxisCount) return;
    m_padAxes[i] = std::clamp(value, -1.0f, 1.0f);
    // Virtual buttons with hysteresis: on above 0.5, off below 0.35 (no flicker at the edge).
    const auto updateVirtual = [this](PadButton b, float v) {
        const bool was = m_padDown[static_cast<std::size_t>(b)];
        setPadButton(b, was ? v > 0.35f : v > 0.5f);
    };
    updateVirtual(PadButton::LeftTrigger, padAxis(PadAxis::LeftTrigger));
    updateVirtual(PadButton::RightTrigger, padAxis(PadAxis::RightTrigger));
    updateVirtual(PadButton::LeftStickUp, -padAxis(PadAxis::LeftY));
    updateVirtual(PadButton::LeftStickDown, padAxis(PadAxis::LeftY));
    updateVirtual(PadButton::LeftStickLeft, -padAxis(PadAxis::LeftX));
    updateVirtual(PadButton::LeftStickRight, padAxis(PadAxis::LeftX));
    updateVirtual(PadButton::RightStickUp, -padAxis(PadAxis::RightY));
    updateVirtual(PadButton::RightStickDown, padAxis(PadAxis::RightY));
    updateVirtual(PadButton::RightStickLeft, -padAxis(PadAxis::RightX));
    updateVirtual(PadButton::RightStickRight, padAxis(PadAxis::RightX));
}

bool InputState::isPadDown(PadButton button) const {
    const auto i = static_cast<std::size_t>(button);
    return i < kPadButtonCount && m_padDown[i];
}

bool InputState::wasPadPressedThisTick(PadButton button) const {
    const auto i = static_cast<std::size_t>(button);
    return i < kPadButtonCount && m_padTickPressed[i];
}

float InputState::padAxis(PadAxis axis) const {
    const auto i = static_cast<std::size_t>(axis);
    if (i >= kPadAxisCount) return 0.0f;
    if (axis == PadAxis::LeftTrigger || axis == PadAxis::RightTrigger) {
        const float t = m_padAxes[i];
        return t < 0.05f ? 0.0f : (t - 0.05f) / 0.95f;
    }
    // Radial dead zone on the whole stick, so diagonals aren't cut off; rescaled so the
    // smallest movement outside the dead zone starts near 0 and full tilt still reaches 1.
    const bool left = (axis == PadAxis::LeftX || axis == PadAxis::LeftY);
    const float x = m_padAxes[static_cast<std::size_t>(left ? PadAxis::LeftX : PadAxis::RightX)];
    const float y = m_padAxes[static_cast<std::size_t>(left ? PadAxis::LeftY : PadAxis::RightY)];
    const float len = std::sqrt(x * x + y * y);
    if (len <= m_stickDeadzone || len < 1e-6f) return 0.0f;
    const float scaled = std::min((len - m_stickDeadzone) / (1.0f - m_stickDeadzone), 1.0f);
    return m_padAxes[i] / len * scaled;
}

void InputState::beginFrame() {
    m_previousKeys = m_currentKeys;
    m_previousMouseButtons = m_currentMouseButtons;
    m_mouseDeltaX = 0.0f;
    m_mouseDeltaY = 0.0f;
    m_mouseWheelDelta = 0.0f;
}

void InputState::setKeyState(Key key, bool isDown) {
    const auto idx = static_cast<std::size_t>(key);
    if (idx < kKeyCount) {
        if (isDown && !m_currentKeys[idx]) m_tickPressed[idx] = true;   // Key repeat doesn't count
        if (!isDown && m_currentKeys[idx]) m_tickReleased[idx] = true;
        m_currentKeys[idx] = isDown;
    }
}

void InputState::setMouseButtonState(MouseButton button, bool isDown) {
    const auto idx = static_cast<std::size_t>(button);
    if (idx < kMouseButtonCount) {
        if (isDown && !m_currentMouseButtons[idx]) m_tickMousePressed[idx] = true;
        m_currentMouseButtons[idx] = isDown;
    }
}

void InputState::addMouseDelta(float dx, float dy) {
    m_mouseDeltaX += dx;
    m_mouseDeltaY += dy;
    m_tickMouseDeltaX += dx;
    m_tickMouseDeltaY += dy;
}

void InputState::setMousePosition(float x, float y) {
    m_mouseX = x;
    m_mouseY = y;
}

void InputState::addMouseWheel(float dy) {
    m_mouseWheelDelta += dy;
    m_tickMouseWheel += dy;
}

bool InputState::isKeyDown(Key key) const {
    const auto idx = static_cast<std::size_t>(key);
    return idx < kKeyCount ? m_currentKeys[idx] : false;
}

bool InputState::wasKeyPressed(Key key) const {
    const auto idx = static_cast<std::size_t>(key);
    return idx < kKeyCount ? (m_currentKeys[idx] && !m_previousKeys[idx]) : false;
}

bool InputState::wasKeyReleased(Key key) const {
    const auto idx = static_cast<std::size_t>(key);
    return idx < kKeyCount ? (!m_currentKeys[idx] && m_previousKeys[idx]) : false;
}

bool InputState::isMouseButtonDown(MouseButton button) const {
    const auto idx = static_cast<std::size_t>(button);
    return idx < kMouseButtonCount ? m_currentMouseButtons[idx] : false;
}

bool InputState::wasMouseButtonPressed(MouseButton button) const {
    const auto idx = static_cast<std::size_t>(button);
    return idx < kMouseButtonCount ? (m_currentMouseButtons[idx] && !m_previousMouseButtons[idx]) : false;
}

bool InputState::wasKeyPressedThisTick(Key key) const {
    const auto idx = static_cast<std::size_t>(key);
    return idx < kKeyCount ? m_tickPressed[idx] : false;
}

bool InputState::wasKeyReleasedThisTick(Key key) const {
    const auto idx = static_cast<std::size_t>(key);
    return idx < kKeyCount ? m_tickReleased[idx] : false;
}

bool InputState::wasMouseButtonPressedThisTick(MouseButton button) const {
    const auto idx = static_cast<std::size_t>(button);
    return idx < kMouseButtonCount ? m_tickMousePressed[idx] : false;
}

void InputState::endTick() {
    m_padTickPressed.fill(false);
    m_tickPressed.fill(false);
    m_tickReleased.fill(false);
    m_tickMousePressed.fill(false);
    m_tickMouseDeltaX = 0.0f;
    m_tickMouseDeltaY = 0.0f;
    m_tickMouseWheel = 0.0f;
}

} // namespace sage
