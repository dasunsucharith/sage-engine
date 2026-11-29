#pragma once

// GameUI: menus, settings screens and HUDs written as RML/RCSS files (HTML/CSS-like),
// rendered with RmlUi (ADR 0004, docs/game_ui.md).
//
//  * Documents are files, e.g. resources/shardfall/ui/main_menu.rml, opened from Lua with
//    gameui.open(path). Saving an .rml or .rcss file reloads the open documents (hot reload).
//  * Lua never gets called from inside RmlUi. Instead, clicks and value changes are queued
//    as events that the game reads with gameui.events() in onTick: simple and safe.
//    An element reports its `data-action` attribute (or its id) as the event's name:
//        <button data-action="play">Play</button>
//  * Drawn after the 3D world and before the F1 developer editor (Dear ImGui), which stays
//    for developer tools.
//  * The UI scales with the window height (designed at 1080p) times the
//    accessibility.uiScale setting; RCSS should use `dp` units.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace sage {

class Localization;
class Window;

struct GameUIEvent {
    int document = 0;
    std::string action;  // data-action attribute, else element id, else tag name
    std::string type;    // "click", "change" or "submit"
    std::string value;   // Form value for change/submit (slider number, checkbox "true"/"false", select value)
};

class GameUI {
public:
    GameUI();
    ~GameUI();
    GameUI(const GameUI&) = delete;
    GameUI& operator=(const GameUI&) = delete;

    // Needs the window's OpenGL context to be current. Loads every font in
    // <projectRoot>/assets/fonts. Returns false (and logs why) if RmlUi can't start; the
    // engine keeps running without game UI.
    bool initialize(Window& window, const std::filesystem::path& projectRoot);
    void shutdown();
    bool isReady() const;

    // Feeds one SDL_Event (as void*). Returns true if the UI used it (e.g. a click on a button).
    bool processEvent(const void* sdlEvent);
    void setViewport(int width, int height);
    void setScale(float uiScale);   // accessibility.uiScale (multiplies the resolution scale)
    void update();                  // Once per frame, before render()
    void render();
    void checkHotReload();          // Reloads documents whose .rml/.rcss files changed
    // Reloads every open document (visibility is kept; text set from Lua is lost, so scripts
    // watch reloadCount() / gameui.reloadCount() and fill it in again).
    void reloadDocuments();
    std::uint64_t reloadCount() const;
    // @{key} in documents is translated with this (nullptr = shown as written). Call
    // reloadDocuments() after changing the language.
    void setLocalization(const Localization* localization);

    // --- Documents (paths relative to the project root) ---
    int open(const std::string& path);  // 0 on failure (the reason is logged)
    void close(int document);
    void closeAll();
    void show(int document, bool modal = false);
    void hide(int document);
    bool isVisible(int document) const;

    // --- Elements (by id inside a document) ---
    bool setText(int document, const std::string& elementId, const std::string& text); // Plain text (escaped)
    bool setRml(int document, const std::string& elementId, const std::string& rml);   // Inner markup
    bool setAttribute(int document, const std::string& elementId, const std::string& name, const std::string& value);
    bool setClass(int document, const std::string& elementId, const std::string& className, bool enabled);
    bool setStyle(int document, const std::string& elementId, const std::string& property, const std::string& value);
    std::string getValue(int document, const std::string& elementId) const;
    bool setValue(int document, const std::string& elementId, const std::string& value);
    bool focus(int document, const std::string& elementId);
    // What has keyboard/gamepad focus: "doc:action" (data-action, else id, else tag), or "".
    std::string focusedDescription() const;

    std::vector<GameUIEvent> drainEvents();
    // True while the mouse is over an interactive element (gameplay should ignore clicks).
    bool wantsMouse() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace sage
