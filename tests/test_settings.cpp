// Settings registry and settings.json (ADR 0007, docs/settings_and_input.md).
#include "test_helpers.h"

#include "sage/core/settings.h"

#include <fstream>

using namespace sage;
using sage_test::TempDir;

TEST_CASE("engine settings have defaults, validate and clamp") {
    Settings s;
    declareEngineSettings(s);
    CHECK(s.getFloat("graphics.fov") == doctest::Approx(72.0f));
    CHECK(s.getBool("graphics.vsync"));
    CHECK(s.getString("graphics.preset") == "high");

    std::string err;
    CHECK(s.set("graphics.fov", 300.0));               // Clamped, not rejected
    CHECK(s.getFloat("graphics.fov") == doctest::Approx(110.0f));
    CHECK_FALSE(s.set("graphics.vsync", "yes", &err)); // Wrong type
    CHECK(err.find("graphics.vsync") != std::string::npos);
    CHECK_FALSE(s.set("graphics.displayMode", "giant", &err));
    CHECK(err.find("windowed") != std::string::npos);  // Lists the valid choices
    CHECK_FALSE(s.set("nope.nothing", 1, &err));
    CHECK(s.getInt("graphics.renderDistance") == 8);
    CHECK(s.set("graphics.renderDistance", 9.6));
    CHECK(s.getInt("graphics.renderDistance") == 10);  // Rounded for int settings
}

TEST_CASE("presets apply many values and switch to custom when one is changed") {
    Settings s;
    declareEngineSettings(s);
    REQUIRE(s.applyPreset("graphics.preset", "low"));
    CHECK(s.getString("graphics.preset") == "low");
    CHECK_FALSE(s.getBool("graphics.shadows"));
    CHECK(s.getInt("graphics.renderDistance") == 5);
    CHECK(s.set("graphics.shadows", true));
    CHECK(s.getString("graphics.preset") == "custom");
    // Settings that no preset controls leave the preset alone.
    REQUIRE(s.applyPreset("graphics.preset", "ultra"));
    CHECK(s.set("graphics.fov", 90.0));
    CHECK(s.getString("graphics.preset") == "ultra");
    CHECK_FALSE(s.applyPreset("graphics.preset", "potato"));
}

TEST_CASE("settings save only changes, reload them, and keep unknown keys") {
    TempDir dir;
    const auto file = dir.path() / "settings.json";
    {
        Settings s;
        declareEngineSettings(s);
        CHECK(s.set("audio.master", 0.25));
        s.setSection("bindings", {{"jump", {"F", ""}}});
        s.setOverride("graphics.vsync", false); // --no-vsync: this run only
        CHECK_FALSE(s.getBool("graphics.vsync"));
        REQUIRE(s.save(file));
    }
    std::ifstream in(file);
    const auto root = nlohmann::json::parse(in);
    CHECK(root["values"].size() == 1);                      // Defaults are not written
    CHECK_FALSE(root["values"].contains("graphics.vsync")); // Overrides are not written

    // A game setting saved earlier, declared AFTER loading (games load later than the engine).
    Settings t;
    dir.write("other.json", R"({ "version": 1, "values": { "audio.master": 0.25, "mygame.difficulty": "hard", "graphics.fov": "wide" } })");
    declareEngineSettings(t);
    REQUIRE(t.load(dir.path() / "other.json"));
    CHECK(t.getFloat("audio.master") == doctest::Approx(0.25f));
    CHECK(t.getFloat("graphics.fov") == doctest::Approx(72.0f)); // Invalid value -> default
    std::string err;
    REQUIRE(t.declareFromJson(R"({ "settings": [ { "key": "mygame.difficulty", "type": "choice",
        "choices": ["easy", "normal", "hard"], "default": "normal", "label": "Difficulty" } ] })", "game.json", err));
    CHECK(t.getString("mygame.difficulty") == "hard");
    CHECK(t.list("mygame").size() == 1);
    CHECK(t.categories().front() == "graphics");

    Settings u;
    declareEngineSettings(u);
    REQUIRE(u.load(file));
    CHECK(u.section("bindings")["jump"][0] == "F");

    // Broken file: reported, defaults kept.
    dir.write("bad.json", "{ not json");
    Settings v;
    declareEngineSettings(v);
    CHECK_FALSE(v.load(dir.path() / "bad.json"));
    CHECK(v.getFloat("audio.master") == doctest::Approx(0.9f));
}

TEST_CASE("settings listeners hear every change") {
    Settings s;
    declareEngineSettings(s);
    std::vector<std::string> heard;
    s.addListener([&](const std::string& key) { heard.push_back(key); });
    s.set("graphics.bloom", false);
    s.set("graphics.bloom", false); // No change, no notification
    s.resetToDefault("graphics.bloom");
    REQUIRE(heard.size() >= 2);
    CHECK(heard[0] == "graphics.bloom");
}
