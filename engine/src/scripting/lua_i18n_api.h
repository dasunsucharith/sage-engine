#pragma once

#include <functional>

namespace sol {
class state;
}

namespace sage {

class Localization;

// Registers the i18n.* Lua namespace. `getLocalization` returns the engine's strings (or null).
void bindI18nLuaApi(sol::state& state, std::function<const Localization*()> getLocalization);

} // namespace sage
