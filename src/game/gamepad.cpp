// Pure gamepad input mapping (deadzone, response curve, and rising-edge detection).
#include "game/gamepad.h"

#include <algorithm>
#include <cmath>

namespace wx {

float GamepadMapper::applyDeadzone(float v, float deadzone) {
    const float clamped = std::clamp(v, -1.0f, 1.0f);
    const float dz = std::clamp(deadzone, 0.0f, 0.99f);
    const float mag = std::fabs(clamped);
    if (mag <= dz) return 0.0f;
    const float scaled = (mag - dz) / (1.0f - dz);
    const float curved = scaled * scaled;
    return clamped < 0.0f ? -curved : curved;
}

void GamepadMapper::applyRadialDeadzone(float x, float y, float& outX, float& outY, float deadzone) {
    const float dz = std::clamp(deadzone, 0.0f, 0.99f);
    const float len = std::hypot(x, y);
    if (len <= dz || len <= 1e-6f) {
        outX = 0.0f;
        outY = 0.0f;
        return;
    }
    const float clampedLen = std::min(len, 1.0f);
    const float scaled = (clampedLen - dz) / (1.0f - dz);
    const float curved = scaled * scaled;
    outX = (x / len) * curved;
    outY = (y / len) * curved;
}

GamepadOutput GamepadMapper::mapState(const GamepadRaw& raw) {
    GamepadOutput out{};

    float lx = 0.0f, ly = 0.0f;
    applyRadialDeadzone(raw.leftX, raw.leftY, lx, ly, deadzone_);
    out.moveForward = -ly;
    out.moveRight = lx;

    float rx = 0.0f, ry = 0.0f;
    applyRadialDeadzone(raw.rightX, raw.rightY, rx, ry, deadzone_);
    out.yaw = rx;
    out.pitch = -ry;
    out.lookYaw = rx;
    out.lookPitch = -ry;

    const float rt = applyDeadzone(std::clamp(raw.rightTrigger, 0.0f, 1.0f), deadzone_);
    const float lt = applyDeadzone(std::clamp(raw.leftTrigger, 0.0f, 1.0f), deadzone_);
    out.thrust = rt - lt;
    out.brake = lt;

    const float rb = raw.held(GamepadRaw::RB) ? 1.0f : 0.0f;
    const float lb = raw.held(GamepadRaw::LB) ? 1.0f : 0.0f;
    out.roll = rb - lb;
    out.boost = raw.held(GamepadRaw::L3) ? 1.0f : 0.0f;

    const uint32_t rising = raw.buttonsMask & ~prevButtonsMask_;
    prevButtonsMask_ = raw.buttonsMask;

    auto edge = [&](GamepadRaw::Button b) { return (rising & static_cast<uint32_t>(b)) != 0; };
    out.pressedInteract = edge(GamepadRaw::A);
    out.pressedCancel = edge(GamepadRaw::B);
    out.pressedScan = edge(GamepadRaw::X);
    out.pressedCockpitOrBoard = edge(GamepadRaw::Y);
    out.pressedPause = edge(GamepadRaw::Start);
    out.pressedDirectory = edge(GamepadRaw::Back);
    out.pressedTabPrev = edge(GamepadRaw::LB);
    out.pressedTabNext = edge(GamepadRaw::RB);
    out.pressedDpadUp = edge(GamepadRaw::DpadUp);
    out.pressedDpadDown = edge(GamepadRaw::DpadDown);
    out.pressedDpadLeft = edge(GamepadRaw::DpadLeft);
    out.pressedDpadRight = edge(GamepadRaw::DpadRight);

    return out;
}

}  // namespace wx
