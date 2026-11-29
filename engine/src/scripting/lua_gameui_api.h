#pragma once

#include <functional>

namespace sol {
class state;
}

namespace sage {

class GameUI;

// Registers the gameui.* Lua namespace. `getUi` returns the engine's GameUI (or null).
void bindGameUiLuaApi(sol::state& state, std::function<GameUI*()> getUi);

} // namespace sage
