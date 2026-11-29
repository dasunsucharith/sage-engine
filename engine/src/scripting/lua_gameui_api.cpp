// Lua gameui.* API: open RML documents and react to clicks (docs/game_ui.md, ADR 0004).
//
//   local menu = gameui.open("resources/my_game/ui/main_menu.rml")
//   gameui.show(menu)
//   function onTick(dt)
//       for _, e in ipairs(gameui.events()) do
//           if e.action == "play" then ... end
//       end
//   end

#include "scripting/lua_gameui_api.h"

#include "sage/ui/game_ui.h"

#include <sol/sol.hpp>

#include <cstdint>

namespace sage {

void bindGameUiLuaApi(sol::state& state, std::function<GameUI*()> getUi) {
    sol::table t = state.create_named_table("gameui");
    const auto ui = [getUi]() -> GameUI* {
        GameUI* g = getUi();
        return (g && g->isReady()) ? g : nullptr;
    };

    t.set_function("isAvailable", [ui]() -> bool { return ui() != nullptr; });
    // Loads an .rml file (path relative to the project root). Returns a document number, or
    // nil if it failed (the reason is in the log). Documents start hidden.
    t.set_function("open", [ui](const std::string& path) -> sol::optional<int> {
        GameUI* g = ui();
        if (!g) return sol::nullopt;
        const int id = g->open(path);
        if (id == 0) return sol::nullopt;
        return id;
    });
    t.set_function("close", [ui](int doc) {
        if (GameUI* g = ui()) g->close(doc);
    });
    // modal = true keeps keyboard focus inside this document.
    t.set_function("show", [ui](int doc, sol::optional<bool> modal) {
        if (GameUI* g = ui()) g->show(doc, modal.value_or(false));
    });
    t.set_function("hide", [ui](int doc) {
        if (GameUI* g = ui()) g->hide(doc);
    });
    t.set_function("isVisible", [ui](int doc) -> bool {
        GameUI* g = ui();
        return g && g->isVisible(doc);
    });
    t.set_function("setText", [ui](int doc, const std::string& id, const std::string& text) -> bool {
        GameUI* g = ui();
        return g && g->setText(doc, id, text);
    });
    t.set_function("setRml", [ui](int doc, const std::string& id, const std::string& rml) -> bool {
        GameUI* g = ui();
        return g && g->setRml(doc, id, rml);
    });
    t.set_function("setAttribute", [ui](int doc, const std::string& id, const std::string& name, const std::string& value) -> bool {
        GameUI* g = ui();
        return g && g->setAttribute(doc, id, name, value);
    });
    t.set_function("setClass", [ui](int doc, const std::string& id, const std::string& cls, bool on) -> bool {
        GameUI* g = ui();
        return g && g->setClass(doc, id, cls, on);
    });
    t.set_function("setStyle", [ui](int doc, const std::string& id, const std::string& prop, const std::string& value) -> bool {
        GameUI* g = ui();
        return g && g->setStyle(doc, id, prop, value);
    });
    t.set_function("getValue", [ui](int doc, const std::string& id) -> std::string {
        GameUI* g = ui();
        return g ? g->getValue(doc, id) : std::string();
    });
    t.set_function("setValue", [ui](int doc, const std::string& id, sol::object value) -> bool {
        GameUI* g = ui();
        if (!g) return false;
        std::string v;
        if (value.is<bool>()) v = value.as<bool>() ? "true" : "false";
        else if (value.is<double>()) v = std::to_string(value.as<double>());
        else if (value.is<std::string>()) v = value.as<std::string>();
        return g->setValue(doc, id, v);
    });
    t.set_function("focus", [ui](int doc, const std::string& id) -> bool {
        GameUI* g = ui();
        return g && g->focus(doc, id);
    });
    // Clicks and value changes since the last call:
    //   { doc = n, action = "play", type = "click" | "change" | "submit", value = "..." }
    t.set_function("events", [ui](sol::this_state ts) -> sol::table {
        sol::state_view lua(ts);
        sol::table out = lua.create_table();
        GameUI* g = ui();
        if (!g) return out;
        int i = 1;
        for (const GameUIEvent& e : g->drainEvents()) {
            sol::table ev = lua.create_table();
            ev["doc"] = e.document;
            ev["action"] = e.action;
            ev["type"] = e.type;
            ev["value"] = e.value;
            out[i++] = ev;
        }
        return out;
    });
    // Debugging/tests: "doc:action" of the focused element (keyboard/gamepad focus), or "".
    t.set_function("focused", [ui]() -> std::string {
        GameUI* g = ui();
        return g ? g->focusedDescription() : std::string();
    });
    // Goes up each time documents reload (file saved, or the language changed). Text set
    // with setText/setRml is gone after a reload, so menus compare this and refill it.
    t.set_function("reloadCount", [ui]() -> std::int64_t {
        GameUI* g = ui();
        return g ? static_cast<std::int64_t>(g->reloadCount()) : 0;
    });
    t.set_function("wantsMouse", [ui]() -> bool {
        GameUI* g = ui();
        return g && g->wantsMouse();
    });
}

} // namespace sage
