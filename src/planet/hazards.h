// Surface planetary thermal/environmental suit hazards and HabitatPod shelter protection.
// Pure C++20 (lives in wx_core) with zero graphics dependencies.
#pragma once

#include <cstdint>

#include "galaxy/system.h"
#include "planet/weather.h"

namespace wx {

// Distance (metres) from a placed HabitatPod structure within which the walker is sheltered.
inline constexpr double kHabitatShelterRangeM = 18.0;

enum class HazardKind : uint8_t {
    None,
    ExtremeHeat,
    CryoFreeze,
    DustAbrasion,
    ToxicRadiation,
};

struct SurfaceHazard {
    HazardKind kind = HazardKind::None;
    float drainPerSec = 0.0f;     // suit shield % drained per second outdoors
    float rechargePerSec = 0.0f;  // suit shield % recharged per second (sheltered or safe world)
    bool sheltered = false;

    const char* label() const;
};

// Evaluates surface environmental hazard for a planet biome, weather state, shelter status,
// and suit/extractor upgrade tier (0..5, reducing drain by up to 40%).
SurfaceHazard evaluateSurfaceHazard(PlanetType type, const WeatherState& weather, bool sheltered,
                                    int extractorOrSuitLevel = 0);

// Advances suit shield percentage over `dt` seconds, clamped to [0, 100].
// Returns true when `shieldPct <= 0.0` (triggering Emergency Recall).
bool stepSuitShield(double& shieldPct, const SurfaceHazard& h, double dt);

}  // namespace wx
