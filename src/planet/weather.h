// Dynamic planetary weather and atmospheric conditions: pure deterministic evaluation from planet
// seed, biome (PlanetType), atmosphere flag, world clock, and altitude. Zero graphics dependencies.
#pragma once

#include <cstdint>

namespace wx {

enum class WeatherKind : uint8_t {
    Clear,
    Overcast,
    Rain,
    Snow,
    DustStorm,
    AshWind,
};

struct WeatherState {
    WeatherKind kind = WeatherKind::Clear;
    float intensity = 0.0f;         // [0, 1], smoothly ramped
    float windSpeedMs = 0.0f;       // m/s (e.g. 2..28 m/s in atmosphere, 0 in vacuum)
    float windHeadingRad = 0.0f;    // radians in [0, 2*pi)
    float visibilityFactor = 1.0f;  // 1.0 clear down to ~0.45 in heavy storm
    float turbulence = 0.0f;        // [0, 1] subtle atmospheric flight buffeting

    const char* label() const;
};

struct WeatherAtmosphereParams {
    float fogDensityBoost = 0.0f;                  // 0.0 clear, up to +1.8 in heavy storms
    float fogTintRgb[3] = {0.58f, 0.62f, 0.68f};   // biome-appropriate storm haze tint in [0, 1]
    float hazeStrength = 0.0f;                     // [0, 0.65] blend weight for storm haze
    float particleDensity = 0.0f;                  // [0, 1] for 3D world-space precipitation
};

// Evaluates deterministic planetary weather at a given world clock (seconds) and altitude (metres).
// `biomeId` corresponds to static_cast<int>(PlanetType).
WeatherState evaluatePlanetaryWeather(uint64_t planetSeed, int biomeId, bool hasAtmosphere, double worldClockSec,
                                      double altitudeM);

// Pure mapping from weather state to shader fog coupling and 3D precipitation parameters.
WeatherAtmosphereParams computeWeatherAtmosphere(const WeatherState& w);

}  // namespace wx
