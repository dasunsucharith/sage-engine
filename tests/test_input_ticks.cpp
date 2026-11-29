// Input seen by fixed-tick gameplay scripts must not depend on the frame rate.
#include "test_helpers.h"

#include "sage/platform/input.h"

using namespace sage;

TEST_CASE("a key press between two ticks is seen by exactly one tick") {
    InputState in;
    // Frame 1: key goes down, no tick runs this frame (high frame rate).
    in.beginFrame();
    in.setKeyState(Key::V, true);
    // Frame 2: still held; the per-frame edge is gone...
    in.beginFrame();
    CHECK_FALSE(in.wasKeyPressed(Key::V));
    // ...but the tick that finally runs still sees the press, once.
    CHECK(in.wasKeyPressedThisTick(Key::V));
    in.endTick();
    CHECK_FALSE(in.wasKeyPressedThisTick(Key::V));
    CHECK(in.isKeyDown(Key::V));

    // A tap shorter than one frame (down and up before the next tick) still counts.
    in.setKeyState(Key::F, true);
    in.setKeyState(Key::F, false);
    CHECK(in.wasKeyPressedThisTick(Key::F));
    CHECK(in.wasKeyReleasedThisTick(Key::F));
    // Key repeat (down while already down) is not a new press.
    in.endTick();
    in.setKeyState(Key::V, true);
    CHECK_FALSE(in.wasKeyPressedThisTick(Key::V));
}

TEST_CASE("mouse motion and clicks accumulate until the next tick") {
    InputState in;
    for (int frame = 0; frame < 3; ++frame) { // Three frames, no tick
        in.beginFrame();
        in.addMouseDelta(2.0f, -1.0f);
        in.addMouseWheel(1.0f);
    }
    CHECK(in.mouseDeltaX() == doctest::Approx(2.0f)); // Per-frame value: last frame only
    CHECK(in.tickMouseDeltaX() == doctest::Approx(6.0f));
    CHECK(in.tickMouseDeltaY() == doctest::Approx(-3.0f));
    CHECK(in.tickMouseWheel() == doctest::Approx(3.0f));
    in.setMouseButtonState(MouseButton::Right, true);
    CHECK(in.wasMouseButtonPressedThisTick(MouseButton::Right));
    in.endTick();
    CHECK(in.tickMouseDeltaX() == doctest::Approx(0.0f));
    CHECK_FALSE(in.wasMouseButtonPressedThisTick(MouseButton::Right));
    CHECK(keyFromName("7") == Key::Num7);
    CHECK(keyFromName("0") == Key::Num0);
}
