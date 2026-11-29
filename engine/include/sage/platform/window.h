#pragma once

#include <functional>
#include <string>
#include <vector>

#include "sage/platform/input.h"

struct SDL_Window;
struct SDL_GLContextState;
struct SDL_Gamepad;
struct SDL_Joystick;

namespace sage {

class InputState;

struct WindowConfig {
    std::string title = "SAGE Engine";
    int width = 1280;
    int height = 720;
    bool vsync = true;
    bool resizable = true;
};

// Cross-platform OS window and OpenGL context wrapper powered by SDL3.
class Window {
public:
    Window() = default;
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool initialize(const WindowConfig& config);
    void shutdown();

    void pollEvents(InputState& input);
    void swapBuffers();
    void setTitle(const std::string& title);
    void setVSync(bool enabled);
    // "windowed", "borderless" (fullscreen desktop) or "fullscreen" (exclusive).
    void setDisplayMode(const std::string& mode);
    // Window size in windowed mode, and the screen mode used by exclusive fullscreen
    // (the closest one the monitor supports). Borderless always uses the desktop size.
    void setResolution(int width, int height);
    // Sizes the monitor supports, largest first (includes the desktop size).
    std::vector<std::pair<int, int>> availableResolutions() const;
    bool hasFocus() const;
    // Queues synthetic input as if the player did it (remote testing / MCP). Coordinates are
    // window pixels; button 1 = left, 2 = middle, 3 = right. Returns false if unknown.
    void injectMouseClick(float x, float y, int button);
    void injectMouseMove(float x, float y);
    bool injectKey(const std::string& sdlKeyName); // "Escape", "W", "Space", "F3"...
    // A VIRTUAL gamepad (created on first use) that behaves exactly like a plugged-in one,
    // for testing gamepad play and menu navigation without hardware. A pressed button is
    // released again automatically one frame later; axes stay where they are set.
    bool virtualPadPress(PadButton button);
    bool virtualPadAxis(PadAxis axis, float value);
    // Relative mouse mode: hidden cursor, unlimited motion (first-person mouse look).
    void setMouseLocked(bool locked);
    bool isMouseLocked() const { return m_mouseLocked; }

    // Optional raw SDL_Event hook (used by Dear ImGui's SDL3 backend)
    void setRawEventCallback(std::function<void(const void*)> callback);

    SDL_Window* nativeWindow() const { return m_window; }
    SDL_GLContextState* nativeGLContext() const { return m_glContext; }

    bool shouldClose() const { return m_shouldClose; }
    void requestClose() { m_shouldClose = true; }

    int width() const { return m_width; }
    int height() const { return m_height; }
    bool wasResized() const { return m_wasResized; }
    void clearResizedFlag() { m_wasResized = false; }

    static double getTimeSeconds();
    // Per-user writable folder for settings and saves, e.g. %APPDATA%/SAGE/<app>/ on Windows.
    // Empty if the platform can't provide one.
    static std::string userDataDirectory(const std::string& app);
    // Folder containing the running executable (with a trailing separator), or "".
    static std::string executableDirectory();
    // A native message box, for errors when there is no console (packaged games).
    static void showErrorBox(const std::string& title, const std::string& message);
    // Sets the window/taskbar icon from a PNG file. Returns false if it can't be loaded.
    bool setIconFromPng(const std::string& pngPath);
    static void* getGLProcAddress(const char* procName);

private:
    bool ensureVirtualPad();

    SDL_Window* m_window = nullptr;
    SDL_GLContextState* m_glContext = nullptr;
    std::function<void(const void*)> m_rawEventCallback;
    int m_width = 0;
    int m_height = 0;
    bool m_shouldClose = false;
    bool m_wasResized = false;
    bool m_sdlVideoInitialized = false;
    bool m_mouseLocked = false;
    std::vector<SDL_Gamepad*> m_gamepads; // Every connected gamepad
    SDL_Joystick* m_virtualPad = nullptr;
    std::vector<int> m_virtualRelease; // SDL buttons to release after the next poll
    bool m_vsync = true;
    std::string m_displayMode = "windowed";
    int m_requestedWidth = 0, m_requestedHeight = 0;
    bool applyFullscreenMode();
};

} // namespace sage
