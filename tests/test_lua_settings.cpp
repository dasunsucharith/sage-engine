// settings.* and input action functions in Lua, with a resource that declares its own
// settings and actions in its manifest (docs/settings_and_input.md).
#include "test_helpers.h"

#include "sage/audio/audio_engine.h"
#include "sage/core/settings.h"
#include "sage/physics/physics_world.h"
#include "sage/platform/input.h"
#include "sage/platform/input_actions.h"
#include "sage/scripting/lua_engine.h"
#include "sage/world/world.h"

using namespace sage;
using sage_test::TempDir;

TEST_CASE("a game declares settings and actions in its manifest and uses them from Lua") {
    TempDir dir;
    dir.write("resources/game/manifest.json", R"({ "name": "game", "scripts": ["main.lua"],
        "settings": "settings.json", "input": "input.json" })");
    dir.write("resources/game/settings.json", R"({ "settings": [
        { "key": "game.difficulty", "type": "choice", "choices": ["easy", "normal", "hard"], "default": "normal", "label": "Difficulty" } ] })");
    dir.write("resources/game/input.json", R"({ "actions": [
        { "name": "jump", "label": "Jump", "category": "Movement", "bindings": ["Space"] } ] })");
    dir.write("resources/game/main.lua", R"LUA(
        result = {}
        function onStart()
            result.default = settings.get("game.difficulty")
            local ok = settings.set("game.difficulty", "hard")
            result.okSet = ok
            local bad, err = settings.set("game.difficulty", "impossible")
            result.badSet = bad
            result.err = err
            result.fov = settings.get("graphics.fov")
            result.listCount = #settings.list("game")
            result.actionCount = #input.actions()
            result.jumpKey = input.actions()[1].bindings[1]
            result.rebound = input.setBinding("jump", 1, "F")
        end
        function onTick(dt)
            if input.wasActionPressed("jump") then result.jumped = true end
        end
    )LUA");

    World world;
    PhysicsWorld physics;
    AudioEngine audio;
    InputState input;
    Settings settings;
    InputActions actions;
    declareEngineSettings(settings);
    REQUIRE(physics.initialize());
    audio.initialize(true);
    LuaEngine lua;
    lua.setSettings(&settings, &actions);
    LuaHostCallbacks cb;
    cb.getTimeSeconds = []() { return 0.0; };
    cb.getRealTimeSeconds = []() { return 0.0; };
    REQUIRE(lua.initialize(dir.path() / "resources", world, physics, audio, input, std::move(cb)));

    std::string out;
    REQUIRE(lua.runSnippet("result.default .. ',' .. tostring(result.okSet) .. ',' .. tostring(result.badSet)", out, "game"));
    CHECK(out.find("normal,true,false") != std::string::npos);
    REQUIRE(lua.runSnippet("result.listCount .. ',' .. result.actionCount .. ',' .. result.jumpKey .. ',' .. result.fov", out, "game"));
    CHECK(out.find("1,1,Space,72") != std::string::npos);
    CHECK(settings.getString("game.difficulty") == "hard");
    // Rebinding from Lua is stored in the settings "bindings" section.
    CHECK(settings.section("bindings")["jump"][0] == "F");

    input.setKeyState(Key::F, true);
    lua.tick(1.0 / 60.0);
    REQUIRE(lua.runSnippet("tostring(result.jumped)", out, "game"));
    CHECK(out.find("true") != std::string::npos);

    lua.shutdown();
    audio.shutdown();
    physics.shutdown();
}
