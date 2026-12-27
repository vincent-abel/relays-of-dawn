// Pure gamepad input mapping (zero GLFW/GL dependencies): radial deadzone, smooth response
// curve, analog flight/on-foot outputs, and rising-edge button triggers.
#pragma once

#include <cstdint>

namespace wx {

// Raw controller state matching standard Xbox / PlayStation / Steam Deck layouts.
struct GamepadRaw {
    enum Button : uint32_t {
        A         = 1u << 0,
        B         = 1u << 1,
        X         = 1u << 2,
        Y         = 1u << 3,
        LB        = 1u << 4,
        RB        = 1u << 5,
        Back      = 1u << 6,
        Start     = 1u << 7,
        DpadUp    = 1u << 8,
        DpadDown  = 1u << 9,
        DpadLeft  = 1u << 10,
        DpadRight = 1u << 11,
        L3        = 1u << 12,
        R3        = 1u << 13,
    };

    float leftX = 0.0f;         // [-1, 1] left (-1) .. right (+1)
    float leftY = 0.0f;         // [-1, 1] up (-1) .. down (+1)
    float rightX = 0.0f;        // [-1, 1] left (-1) .. right (+1)
    float rightY = 0.0f;        // [-1, 1] up (-1) .. down (+1)
    float leftTrigger = 0.0f;   // [0, 1]
    float rightTrigger = 0.0f;  // [0, 1]
    uint32_t buttonsMask = 0;

    bool held(Button b) const { return (buttonsMask & static_cast<uint32_t>(b)) != 0; }
};

// Processed analog controls and rising-edge button triggers for one frame.
struct GamepadOutput {
    // Analog flight / on-foot controls (after radial deadzone + smooth quadratic curve).
    float moveForward = 0.0f;   // [-1, 1] +1 forward (-leftY)
    float moveRight = 0.0f;     // [-1, 1] +1 right (+leftX)
    float pitch = 0.0f;         // [-1, 1] +1 nose up (-rightY)
    float yaw = 0.0f;           // [-1, 1] +1 right (+rightX)
    float roll = 0.0f;          // [-1, 1] RB - LB
    float lookYaw = 0.0f;       // [-1, 1] +1 right (+rightX)
    float lookPitch = 0.0f;     // [-1, 1] +1 up (-rightY)
    float thrust = 0.0f;        // [-1, 1] RT - LT
    float brake = 0.0f;         // [0, 1]  LT
    float boost = 0.0f;         // [0, 1]  L3 held

    // Rising-edge triggers (true only on the initial press frame, never repeating).
    bool pressedInteract = false;        // A
    bool pressedCancel = false;          // B
    bool pressedScan = false;            // X
    bool pressedCockpitOrBoard = false;  // Y
    bool pressedPause = false;           // Start
    bool pressedDirectory = false;       // Back
    bool pressedTabPrev = false;         // LB
    bool pressedTabNext = false;         // RB
    bool pressedDpadUp = false;          // DpadUp
    bool pressedDpadDown = false;        // DpadDown
    bool pressedDpadLeft = false;        // DpadLeft
    bool pressedDpadRight = false;       // DpadRight

    bool anyPressed() const {
        return pressedInteract || pressedCancel || pressedScan || pressedCockpitOrBoard ||
               pressedPause || pressedDirectory || pressedTabPrev || pressedTabNext ||
               pressedDpadUp || pressedDpadDown || pressedDpadLeft || pressedDpadRight;
    }
};

class GamepadMapper {
public:
    static constexpr float kDefaultDeadzone = 0.16f;

    explicit GamepadMapper(float deadzone = kDefaultDeadzone) : deadzone_(deadzone) {}

    // Applies deadzone clamping and a smooth monotonic quadratic curve to a 1D axis in [-1, 1].
    static float applyDeadzone(float v, float deadzone = kDefaultDeadzone);

    // Applies radial deadzone + smooth quadratic curve to a 2D stick in [-1, 1]^2.
    static void applyRadialDeadzone(float x, float y, float& outX, float& outY, float deadzone = kDefaultDeadzone);

    // Maps raw controller state to analog controls and rising-edge button triggers.
    GamepadOutput mapState(const GamepadRaw& raw);

    // Resets button-edge tracking (e.g. when a controller disconnects).
    void reset() { prevButtonsMask_ = 0; }

    float deadzone() const { return deadzone_; }
    void setDeadzone(float deadzone) { deadzone_ = deadzone; }

private:
    float deadzone_ = kDefaultDeadzone;
    uint32_t prevButtonsMask_ = 0;
};

}  // namespace wx
