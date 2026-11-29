// Input action map and rebinding (ADR 0007).
#include "test_helpers.h"

#include "sage/platform/input_actions.h"

using namespace sage;

namespace {
InputActions makeActions() {
    InputActions a;
    std::string err;
    const bool ok = a.declareFromJson(R"({ "actions": [
        { "name": "jump", "label": "Jump", "category": "Movement", "bindings": ["Space"] },
        { "name": "forward", "label": "Forward", "category": "Movement", "bindings": ["W", "Up"] },
        { "name": "attack", "label": "Break / attack", "category": "Actions", "bindings": ["MouseLeft"] },
        { "name": "camera", "label": "Switch camera", "category": "Actions", "bindings": ["V"] }
    ] })", "input.json", err);
    REQUIRE(ok);
    return a;
}
} // namespace

TEST_CASE("actions follow their key and mouse bindings") {
    InputActions a = makeActions();
    InputState in;
    in.setKeyState(Key::Up, true);
    CHECK(a.isDown("forward", in)); // Secondary binding
    CHECK(a.wasPressed("forward", in));
    CHECK_FALSE(a.isDown("jump", in));
    in.setMouseButtonState(MouseButton::Left, true);
    CHECK(a.wasPressed("attack", in));
    in.endTick();
    CHECK_FALSE(a.wasPressed("attack", in));
    CHECK(a.isDown("attack", in));
    CHECK_FALSE(a.isDown("unknown", in));

    std::string err;
    InputActions bad;
    CHECK_FALSE(bad.declareFromJson(R"({ "actions": [ { "name": "x", "bindings": ["Banana"] } ] })", "bad.json", err));
    CHECK(err.find("Banana") != std::string::npos);
}

TEST_CASE("rebinding captures the next press, reports conflicts and persists") {
    InputActions a = makeActions();
    InputState in;
    a.startCapture("jump", 0);
    CHECK(a.isCapturing());
    in.setKeyState(Key::F, true);
    CHECK(a.updateCapture(in));
    CHECK_FALSE(a.isCapturing());
    CHECK(a.find("jump")->bindings[0].name() == "F");
    in.endTick();

    // Escape cancels a capture without binding it.
    a.startCapture("camera", 1);
    in.setKeyState(Key::Escape, true);
    CHECK_FALSE(a.updateCapture(in));
    CHECK_FALSE(a.isCapturing());
    CHECK_FALSE(a.find("camera")->bindings[1].isSet());

    // W is used by "forward" in the same category; a different category is no conflict.
    CHECK(a.conflicts("jump", InputBinding::parse("W")) == std::vector<std::string>{"forward"});
    CHECK(a.conflicts("camera", InputBinding::parse("W")).empty());

    const auto saved = a.saveOverrides();
    CHECK(saved.size() == 1);
    CHECK(saved["jump"][0] == "F");
    InputActions b = makeActions();
    b.loadOverrides(saved);
    CHECK(b.find("jump")->bindings[0].name() == "F");
    b.resetToDefaults("jump");
    CHECK(b.find("jump")->bindings[0].name() == "Space");
    CHECK(keyName(Key::Num3) == "3");
    CHECK(InputBinding::parse("mouseright").name() == "MouseRight");
}

TEST_CASE("gamepad: dead zone, virtual stick buttons and the gamepad slot") {
    InputState in;
    in.setGamepadConnected(true);
    in.setPadAxis(PadAxis::LeftX, 0.1f); // Inside the 0.18 dead zone
    CHECK(in.padAxis(PadAxis::LeftX) == doctest::Approx(0.0f));
    in.setPadAxis(PadAxis::LeftX, 1.0f);
    CHECK(in.padAxis(PadAxis::LeftX) == doctest::Approx(1.0f)); // Full tilt still reaches 1
    CHECK(in.isPadDown(PadButton::LeftStickRight));
    in.setPadAxis(PadAxis::LeftX, 0.55f); // 0.45 after the dead zone: on stays on until below 0.35
    CHECK(in.isPadDown(PadButton::LeftStickRight));
    in.setPadAxis(PadAxis::LeftX, 0.2f);
    CHECK_FALSE(in.isPadDown(PadButton::LeftStickRight));

    InputActions a;
    std::string err;
    REQUIRE(a.declareFromJson(R"({ "actions": [
        { "name": "jump", "bindings": ["Space"], "gamepad": "PadA" },
        { "name": "forward", "bindings": ["W"], "gamepad": "PadLeftStickUp" } ] })", "pad.json", err));
    CHECK(a.find("jump")->bindings[InputActions::kGamepadSlot].name() == "PadA");
    in.setPadButton(PadButton::A, true);
    CHECK(a.wasPressed("jump", in));
    in.setPadAxis(PadAxis::LeftY, -0.9f); // Stick pushed forward (up = negative Y)
    CHECK(a.isDown("forward", in));

    // Rebinding the gamepad slot listens to gamepad buttons only.
    in.endTick();
    a.startCapture("jump", InputActions::kGamepadSlot);
    in.setKeyState(Key::G, true);
    CHECK_FALSE(a.updateCapture(in));
    in.setPadButton(PadButton::X, true);
    CHECK(a.updateCapture(in));
    CHECK(a.find("jump")->bindings[InputActions::kGamepadSlot].name() == "PadX");

    // Saves from before gamepads (two slots) keep the default gamepad binding.
    InputActions b;
    REQUIRE(b.declareFromJson(R"({ "actions": [ { "name": "jump", "bindings": ["Space"], "gamepad": "PadA" } ] })", "pad.json", err));
    b.loadOverrides(nlohmann::json::parse(R"({ "jump": ["F", ""] })"));
    CHECK(b.find("jump")->bindings[0].name() == "F");
    CHECK(b.find("jump")->bindings[InputActions::kGamepadSlot].name() == "PadA");
    CHECK_FALSE(InputActions().declareFromJson(R"({ "actions": [ { "name": "x", "gamepad": "PadZ" } ] })", "bad.json", err));
    CHECK(err.find("PadZ") != std::string::npos);
}
