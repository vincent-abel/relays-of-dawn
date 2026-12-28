// Deterministic planetary geological landmarks (canyons, impact craters, thermal geysers,
// crystal caverns): pure core module with zero graphics dependencies.
#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "galaxy/system.h"

namespace wx {

enum class LandmarkKind : uint8_t {
    Canyon = 0,
    ImpactCrater = 1,
    ThermalGeyser = 2,
    CrystalCavern = 3
};

struct SurfaceLandmark {
    uint64_t id = 0;
    LandmarkKind kind = LandmarkKind::Canyon;
    dvec3 unitDir{0, 1, 0};       // unit direction on planet sphere (planet frame)
    double radiusM = 0.0;         // 140..420 m for Canyons/Craters, 18..45 m for Geysers/Crystal Caverns
    double depthOrHeightM = 0.0;  // carve depth / crater depth / plume height (metres)
    double cyclePeriodSec = 0.0;  // periodic geyser eruption period in seconds (14..28 s for ThermalGeyser)

    const char* label() const {
        switch (kind) {
            case LandmarkKind::Canyon: return "Canyon";
            case LandmarkKind::ImpactCrater: return "Impact Crater";
            case LandmarkKind::ThermalGeyser: return "Thermal Geyser";
            case LandmarkKind::CrystalCavern: return "Crystal Cavern";
        }
        return "Landmark";
    }
};

// Deterministically generates biome-matched geological landmarks around `focusDir` within
// `searchRadiusM` (metres) on a planet of radius `planetRadiusM` (metres).
// Results are sorted by surface distance from `focusDir` ascending (tie-broken by `id`).
std::vector<SurfaceLandmark> generatePlanetLandmarks(uint64_t planetSeed, PlanetType type, double planetRadiusM,
                                                     const dvec3& focusDir, double searchRadiusM);

// Smooth analytical terrain height delta in metres for a landmark at surface distance `distM`
// and local azimuth `alongAngleRad`. Returns exact 0.0 for `distM >= lm.radiusM` with zero
// discontinuity at the boundary.
double evaluateLandmarkHeightDelta(const SurfaceLandmark& lm, double distM, double alongAngleRad);

// Periodic steam plume eruption intensity in [0.0, 1.0] for ThermalGeyser landmarks; returns 0.0f
// for all other landmark kinds or non-positive cycle periods.
float evaluateGeyserEruption(const SurfaceLandmark& lm, double worldClockSec);

// Evaluates the combined terrain height delta in kilometres at unit direction `dir` on the planet
// sphere across all nearby deterministic landmarks (fast 3x3x3 cell lookup for terrain chunks).
double evaluateLandmarkFieldKm(uint64_t planetSeed, PlanetType type, double planetRadiusM, const dvec3& dir);

// Whether a place on a planet (unit direction, in the planet's frame) lies inside a crystal cavern.
bool inCrystalCavern(uint64_t planetSeed, PlanetType type, double planetRadiusM, const dvec3& dir);

}  // namespace wx
