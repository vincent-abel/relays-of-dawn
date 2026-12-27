// Unit tests for pure gamepad input mapping (src/game/gamepad.{h,cpp}).
#include <cmath>
#include <cstdio>

#include "game/gamepad.h"

using namespace wx;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

namespace {

bool approx(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

void testDeadzoneClampingAndMonotonicRamp() {
    // Inside deadzone -> exact 0.0f.
    CHECK(GamepadMapper::applyDeadzone(0.0f) == 0.0f);
    CHECK(GamepadMapper::applyDeadzone(0.10f) == 0.0f);
    CHECK(GamepadMapper::applyDeadzone(0.16f) == 0.0f);
    CHECK(GamepadMapper::applyDeadzone(-0.16f) == 0.0f);
    CHECK(GamepadMapper::applyDeadzone(-0.05f) == 0.0f);

    // Full deflection -> +/- 1.0f (including clamping beyond [-1, 1]).
    CHECK(approx(GamepadMapper::applyDeadzone(1.0f), 1.0f));
    CHECK(approx(GamepadMapper::applyDeadzone(-1.0f), -1.0f));
    CHECK(approx(GamepadMapper::applyDeadzone(1.5f), 1.0f));
    CHECK(approx(GamepadMapper::applyDeadzone(-1.5f), -1.0f));

    // Smooth strictly monotonic ramp from deadzone edge to 1.0f, symmetric for negative values.
    float prev = 0.0f;
    for (int i = 17; i <= 100; ++i) {
        const float v = float(i) / 100.0f;
        const float pos = GamepadMapper::applyDeadzone(v);
        const float neg = GamepadMapper::applyDeadzone(-v);
        CHECK(pos > prev);
        CHECK(pos <= 1.0f);
        CHECK(approx(neg, -pos));
        prev = pos;
    }

    // Radial deadzone: diagonal inside radius 0.16f -> (0, 0); outside -> unit direction scaled.
    float ox = 1.0f, oy = 1.0f;
    GamepadMapper::applyRadialDeadzone(0.11f, 0.11f, ox, oy);   // hypot ~ 0.1555 <= 0.16
    CHECK(ox == 0.0f && oy == 0.0f);
    GamepadMapper::applyRadialDeadzone(0.8f, 0.6f, ox, oy);     // hypot == 1.0
    CHECK(approx(ox, 0.8f) && approx(oy, 0.6f));
}

void testRisingEdgeButtonDetection() {
    GamepadMapper mapper;
    GamepadRaw raw{};

    // Idle frame: no triggers.
    GamepadOutput out = mapper.mapState(raw);
    CHECK(!out.anyPressed());

    // Press A + Start: both fire on first frame.
    raw.buttonsMask = GamepadRaw::A | GamepadRaw::Start;
    out = mapper.mapState(raw);
    CHECK(out.pressedInteract);
    CHECK(out.pressedPause);
    CHECK(!out.pressedCancel);
    CHECK(!out.pressedScan);

    // Hold A + Start: rising edges must be false (never repeating).
    out = mapper.mapState(raw);
    CHECK(!out.pressedInteract);
    CHECK(!out.pressedPause);
    CHECK(!out.anyPressed());

    // Hold A + Start and press X + DpadDown: only newly pressed buttons fire.
    raw.buttonsMask = GamepadRaw::A | GamepadRaw::Start | GamepadRaw::X | GamepadRaw::DpadDown;
    out = mapper.mapState(raw);
    CHECK(!out.pressedInteract);
    CHECK(!out.pressedPause);
    CHECK(out.pressedScan);
    CHECK(out.pressedDpadDown);

    // Release A, keep Start held: nothing fires.
    raw.buttonsMask = GamepadRaw::Start;
    out = mapper.mapState(raw);
    CHECK(!out.anyPressed());

    // Repress A while Start stays held: A fires again, Start does not.
    raw.buttonsMask = GamepadRaw::A | GamepadRaw::Start;
    out = mapper.mapState(raw);
    CHECK(out.pressedInteract);
    CHECK(!out.pressedPause);

    // Reset clears previous button state (e.g. controller reconnect).
    mapper.reset();
    out = mapper.mapState(raw);
    CHECK(out.pressedInteract);
    CHECK(out.pressedPause);

    // Verify remaining button mappings (B, Y, Back, LB, RB, DpadUp/Left/Right).
    mapper.reset();
    raw.buttonsMask = GamepadRaw::B | GamepadRaw::Y | GamepadRaw::Back | GamepadRaw::LB | GamepadRaw::RB |
                      GamepadRaw::DpadUp | GamepadRaw::DpadLeft | GamepadRaw::DpadRight;
    out = mapper.mapState(raw);
    CHECK(out.pressedCancel);
    CHECK(out.pressedCockpitOrBoard);
    CHECK(out.pressedDirectory);
    CHECK(out.pressedTabPrev);
    CHECK(out.pressedTabNext);
    CHECK(out.pressedDpadUp);
    CHECK(out.pressedDpadLeft);
    CHECK(out.pressedDpadRight);
}

void testAnalogFlightAndTriggerMapping() {
    GamepadMapper mapper;

    // Centered sticks and released triggers produce exact zeros.
    {
        GamepadRaw raw{};
        raw.leftX = 0.05f;
        raw.leftY = -0.08f;
        raw.rightX = -0.10f;
        raw.rightY = 0.10f;
        raw.leftTrigger = 0.05f;
        raw.rightTrigger = 0.12f;
        const GamepadOutput out = mapper.mapState(raw);
        CHECK(out.moveForward == 0.0f && out.moveRight == 0.0f);
        CHECK(out.pitch == 0.0f && out.yaw == 0.0f && out.roll == 0.0f);
        CHECK(out.lookYaw == 0.0f && out.lookPitch == 0.0f);
        CHECK(out.thrust == 0.0f && out.brake == 0.0f && out.boost == 0.0f);
    }

    // RT - LT thrust & brake.
    {
        GamepadRaw raw{};
        raw.rightTrigger = 1.0f;
        raw.leftTrigger = 0.0f;
        GamepadOutput out = mapper.mapState(raw);
        CHECK(approx(out.thrust, 1.0f));
        CHECK(approx(out.brake, 0.0f));

        raw.rightTrigger = 0.0f;
        raw.leftTrigger = 1.0f;
        out = mapper.mapState(raw);
        CHECK(approx(out.thrust, -1.0f));
        CHECK(approx(out.brake, 1.0f));

        raw.rightTrigger = 1.0f;
        raw.leftTrigger = 1.0f;
        out = mapper.mapState(raw);
        CHECK(approx(out.thrust, 0.0f));
        CHECK(approx(out.brake, 1.0f));
    }

    // RB - LB roll & L3 boost.
    {
        GamepadRaw raw{};
        raw.buttonsMask = GamepadRaw::RB;
        CHECK(approx(mapper.mapState(raw).roll, 1.0f));

        raw.buttonsMask = GamepadRaw::LB;
        CHECK(approx(mapper.mapState(raw).roll, -1.0f));

        raw.buttonsMask = GamepadRaw::LB | GamepadRaw::RB | GamepadRaw::L3;
        const GamepadOutput out = mapper.mapState(raw);
        CHECK(approx(out.roll, 0.0f));
        CHECK(approx(out.boost, 1.0f));
    }

    // Stick axes: left stick moveForward (-leftY) / moveRight (+leftX); right stick yaw/pitch/look.
    {
        GamepadRaw raw{};
        raw.leftX = 1.0f;
        raw.leftY = 0.0f;
        raw.rightX = 0.0f;
        raw.rightY = -1.0f;   // pushed up -> nose/look up (+1)
        GamepadOutput out = mapper.mapState(raw);
        CHECK(approx(out.moveRight, 1.0f));
        CHECK(approx(out.moveForward, 0.0f));
        CHECK(approx(out.pitch, 1.0f));
        CHECK(approx(out.lookPitch, 1.0f));
        CHECK(approx(out.yaw, 0.0f));

        raw.leftX = 0.0f;
        raw.leftY = -1.0f;    // pushed forward -> moveForward (+1)
        raw.rightX = -1.0f;   // pushed left -> yaw/lookYaw (-1)
        raw.rightY = 0.0f;
        out = mapper.mapState(raw);
        CHECK(approx(out.moveForward, 1.0f));
        CHECK(approx(out.moveRight, 0.0f));
        CHECK(approx(out.yaw, -1.0f));
        CHECK(approx(out.lookYaw, -1.0f));
    }
}

}  // namespace

int main() {
    testDeadzoneClampingAndMonotonicRamp();
    testRisingEdgeButtonDetection();
    testAnalogFlightAndTriggerMapping();
    if (failures > 0) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("test_gamepad: ok\n");
    return 0;
}
