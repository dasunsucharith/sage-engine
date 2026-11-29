// Translation files and the language setting (ADR 0008, docs/translations.md).
#include "test_helpers.h"

#include "sage/core/localization.h"
#include "sage/core/settings.h"

#include <chrono>
#include <filesystem>

using namespace sage;
using sage_test::TempDir;

TEST_CASE("translation files nest keys, fall back to English and format placeholders") {
    TempDir dir;
    dir.write("lang/en.json", R"({ "_language": "English", "menu": { "play": "Play", "quit": "Quit" },
                                   "loading": { "detail": "{1} chunks ready, {2} to go" } })");
    dir.write("lang/es.json", R"({ "_language": "Español", "menu": { "play": "Jugar" },
                                   "loading": { "detail": "Faltan {2}; {1} listos" } })");
    Localization loc;
    CHECK(loc.addFolder(dir.path() / "lang") == 2);
    CHECK(loc.addFolder(dir.path() / "missing") == 0); // Not an error

    CHECK(loc.translate("menu.play") == "Play");
    loc.setLanguage("es");
    CHECK(loc.language() == "es");
    CHECK(loc.translate("menu.play") == "Jugar");
    CHECK(loc.translate("menu.quit") == "Quit");                  // Missing in Spanish -> English
    CHECK(loc.translate("menu.nope") == "menu.nope");             // Missing everywhere -> the key
    CHECK(loc.translate("menu.nope", "Fallback") == "Fallback");
    CHECK(loc.format("loading.detail", {"12", "3"}) == "Faltan 3; 12 listos"); // Order can differ
    CHECK(loc.translateText("<b>@{menu.play}</b> / @{menu.quit}") == "<b>Jugar</b> / Quit");
    CHECK(loc.translateText("no tokens, email@example.com") == "no tokens, email@example.com");

    const auto langs = loc.languages();
    REQUIRE(langs.size() == 2);
    CHECK(langs[0] == "en");
    CHECK(loc.languageName("es") == "Español");

    loc.setLanguage("xx"); // Unknown -> English
    CHECK(loc.language() == "en");
}

TEST_CASE("later folders reword strings and bad files are skipped") {
    TempDir dir;
    dir.write("engine/en.json", R"({ "menu": { "play": "Play" } })");
    dir.write("game/en.json", R"({ "menu": { "play": "Start adventure" } })");
    dir.write("game/fr.json", R"({ "menu": { "play": 5 } })"); // Not a string
    Localization loc;
    loc.addFolder(dir.path() / "engine");
    CHECK(loc.addFolder(dir.path() / "game") == 1);
    CHECK(loc.translate("menu.play") == "Start adventure");
    CHECK(loc.languages().size() == 1);
    std::string error;
    CHECK_FALSE(loc.addJson("de", "{ broken", "de.json", error));
    CHECK(error.find("de.json") != std::string::npos);
}

TEST_CASE("a saved language a game adds later is kept until it is declared") {
    TempDir dir;
    const auto file = dir.write("settings.json", R"({ "version": 1, "values": { "accessibility.language": "fr" } })");
    Settings s;
    declareEngineSettings(s);
    REQUIRE(s.load(file));
    Localization loc;
    std::string error;
    REQUIRE(loc.addJson("en", R"({ "_language": "English" })", "en", error));
    declareLanguageSetting(s, loc);
    CHECK(s.getString("accessibility.language") == "en"); // French isn't loaded yet
    REQUIRE(loc.addJson("fr", R"({ "_language": "Français" })", "fr", error));
    declareLanguageSetting(s, loc);                         // The game's lang folder arrived
    CHECK(s.getString("accessibility.language") == "fr");
    // Choosing English again really replaces the kept value.
    CHECK(s.set("accessibility.language", "en"));
    REQUIRE(s.save(file));
    Settings again;
    declareEngineSettings(again);
    again.load(file);
    declareLanguageSetting(again, loc);
    CHECK(again.getString("accessibility.language") == "en");
}

TEST_CASE("saving a translation file reloads its strings") {
    TempDir dir;
    const auto file = dir.write("lang/en.json", R"({ "menu": { "play": "Play" } })");
    Localization loc;
    REQUIRE(loc.addFolder(dir.path() / "lang") == 1);
    CHECK_FALSE(loc.reloadIfChanged());

    dir.write("lang/en.json", R"({ "menu": { "play": "Start" } })");
    // Make sure the write time differs even on file systems with coarse timestamps.
    std::filesystem::last_write_time(file, std::filesystem::last_write_time(file) + std::chrono::seconds(2));
    CHECK(loc.reloadIfChanged());
    CHECK(loc.translate("menu.play") == "Start");
    CHECK_FALSE(loc.reloadIfChanged());

    dir.write("lang/es.json", R"({ "menu": { "play": "Jugar" } })"); // A new language file
    CHECK(loc.reloadIfChanged());
    CHECK(loc.languages().size() == 2);
}
