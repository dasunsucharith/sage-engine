#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace sage {

// Platform-independent key codes (maps directly to Lua input.isKeyDown("W"))
enum class Key : std::size_t {
    Unknown = 0,
    A, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Up, Down, Left, Right,
    Space, Escape, Enter, Tab,
    LeftShift, RightShift, LeftControl, RightControl,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9, // Top-row digits ("0".."9" in Lua)
    Count
};

enum class MouseButton : std::size_t {
    Left = 0,
    Middle,
    Right,
    Count
};

// Case-insensitive lookup for scripting and config files (e.g. "W", "Space", "Escape")
Key keyFromName(std::string_view name);

// Stores keyboard and mouse input state.
//
// Two clocks read input: the engine itself (once per rendered FRAME) and gameplay scripts
// (once per fixed 60 Hz TICK). At 144 FPS most frames run no tick, so per-frame "pressed"
// flags and mouse motion would be lost before a script ever saw them. The *ThisTick /
// tickMouse* functions therefore collect everything since the last tick until endTick().
class InputState {
public:
    void beginFrame();

    void setKeyState(Key key, bool isDown);
    void setMouseButtonState(MouseButton button, bool isDown);
    void addMouseDelta(float dx, float dy);
    void setMousePosition(float x, float y);
    void addMouseWheel(float dy);

    bool isKeyDown(Key key) const;
    bool wasKeyPressed(Key key) const;
    bool wasKeyReleased(Key key) const;

    bool isMouseButtonDown(MouseButton button) const;
    bool wasMouseButtonPressed(MouseButton button) const;

    // --- Per fixed tick (gameplay scripts) ---
    bool wasKeyPressedThisTick(Key key) const;
    bool wasKeyReleasedThisTick(Key key) const;
    bool wasMouseButtonPressedThisTick(MouseButton button) const;
    float tickMouseDeltaX() const { return m_tickMouseDeltaX; }
    float tickMouseDeltaY() const { return m_tickMouseDeltaY; }
    float tickMouseWheel() const { return m_tickMouseWheel; }
    void endTick(); // Called by the engine after every fixed tick

    float mouseX() const { return m_mouseX; }
    float mouseY() const { return m_mouseY; }
    float mouseDeltaX() const { return m_mouseDeltaX; }
    float mouseDeltaY() const { return m_mouseDeltaY; }
    float mouseWheelDelta() const { return m_mouseWheelDelta; }

private:
    static constexpr std::size_t kKeyCount = static_cast<std::size_t>(Key::Count);
    static constexpr std::size_t kMouseButtonCount = static_cast<std::size_t>(MouseButton::Count);

    std::array<bool, kKeyCount> m_currentKeys{};
    std::array<bool, kKeyCount> m_previousKeys{};
    std::array<bool, kMouseButtonCount> m_currentMouseButtons{};
    std::array<bool, kMouseButtonCount> m_previousMouseButtons{};
    float m_mouseX = 0.0f;
    float m_mouseY = 0.0f;
    float m_mouseDeltaX = 0.0f;
    float m_mouseDeltaY = 0.0f;
    float m_mouseWheelDelta = 0.0f;

    std::array<bool, kKeyCount> m_tickPressed{};
    std::array<bool, kKeyCount> m_tickReleased{};
    std::array<bool, kMouseButtonCount> m_tickMousePressed{};
    float m_tickMouseDeltaX = 0.0f;
    float m_tickMouseDeltaY = 0.0f;
    float m_tickMouseWheel = 0.0f;
};

} // namespace sage
