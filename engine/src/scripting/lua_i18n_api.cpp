// Lua i18n.* API: translated text (docs/translations.md, ADR 0008).
//
//   gameui.setText(menu, "title", i18n.t("menu.play"))
//   i18n.t("loading.detail", done, queued)   -- "{1} chunks ready, {2} to go"
//   if i18n.has("setting." .. key .. ".label") then ... end
//
// The language is the accessibility.language setting: settings.set("accessibility.language", "es").

#include "scripting/lua_i18n_api.h"

#include "sage/core/localization.h"

#include <sol/sol.hpp>

#include <cstdint>

#include <cmath>
#include <string>
#include <vector>

namespace sage {

namespace {

std::string toText(const sol::object& o) {
    if (o.is<std::string>()) return o.as<std::string>();
    if (o.is<bool>()) return o.as<bool>() ? "true" : "false";
    if (o.is<double>()) {
        // Integers (and whole floats such as seeds) print without ".0"; doubles hold every
        // 32-bit seed exactly.
        const double d = o.as<double>();
        if (std::abs(d) < 9.0e15 && d == static_cast<double>(static_cast<long long>(d))) {
            return std::to_string(static_cast<long long>(d));
        }
        std::string s = std::to_string(d);
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
        return s;
    }
    return "";
}

} // namespace

void bindI18nLuaApi(sol::state& state, std::function<const Localization*()> getLocalization) {
    sol::table t = state.create_named_table("i18n");

    // i18n.t(key, ...): the translated string, with {1}, {2}... replaced by the extra
    // arguments. Missing in this language -> English -> the key itself.
    t.set_function("t", [getLocalization](const std::string& key, sol::variadic_args args) -> std::string {
        const Localization* loc = getLocalization();
        std::vector<std::string> values;
        for (const sol::object& a : args) values.push_back(toText(a));
        if (!loc) return key;
        return values.empty() ? loc->translate(key) : loc->format(key, values);
    });
    // i18n.get(key, fallback): like t() without arguments, but returns `fallback` (not the
    // key) when no language has the string. For text that has a built-in English default.
    t.set_function("get", [getLocalization](const std::string& key, const std::string& fallback) -> std::string {
        const Localization* loc = getLocalization();
        return loc ? loc->translate(key, fallback) : fallback;
    });
    t.set_function("has", [getLocalization](const std::string& key) -> bool {
        const Localization* loc = getLocalization();
        return loc && loc->has(key);
    });
    t.set_function("language", [getLocalization]() -> std::string {
        const Localization* loc = getLocalization();
        return loc ? loc->language() : "en";
    });
    // { { code = "en", name = "English" }, { code = "es", name = "Español" } }
    t.set_function("languages", [getLocalization](sol::this_state ts) -> sol::table {
        sol::state_view lua(ts);
        sol::table out = lua.create_table();
        const Localization* loc = getLocalization();
        if (!loc) return out;
        int i = 1;
        for (const std::string& code : loc->languages()) {
            sol::table entry = lua.create_table();
            entry["code"] = code;
            entry["name"] = loc->languageName(code);
            out[i++] = entry;
        }
        return out;
    });
    // Goes up when strings or the language change: menus that build text in Lua compare it
    // each tick and rebuild.
    t.set_function("revision", [getLocalization]() -> std::int64_t {
        const Localization* loc = getLocalization();
        return loc ? static_cast<std::int64_t>(loc->revision()) : 0;
    });
}

} // namespace sage
