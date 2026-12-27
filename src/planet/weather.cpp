#include "planet/weather.h"

#include <algorithm>
#include <cmath>

#include "core/math.h"
#include "galaxy/system.h"

namespace wx {

namespace {

constexpr double kWeatherFadeStartM = 6000.0;
constexpr double kWeatherCeilingM = 12000.0;
constexpr double kTwoPi = 2.0 * kPi;

uint64_t splitMix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

double unitFromHash(uint64_t h) {
    // 53-bit uniform double in [0, 1).
    return static_cast<double>(h >> 11) * (1.0 / 9007199254740992.0);
}

double wrapPhase(double t, double period) {
    double m = std::fmod(t, period);
    if (m < 0.0) m += period;
    return (m / period) * kTwoPi;
}

WeatherKind precipitationForBiome(int biomeId) {
    switch (static_cast<PlanetType>(biomeId)) {
        case PlanetType::Terran:
        case PlanetType::Ocean:
            return WeatherKind::Rain;
        case PlanetType::Ice:
        case PlanetType::IceGiant:
            return WeatherKind::Snow;
        case PlanetType::Lava:
            return WeatherKind::AshWind;
        case PlanetType::Desert:
        case PlanetType::Barren:
        case PlanetType::GasGiant:
        default:
            return WeatherKind::DustStorm;
    }
}

}  // namespace

const char* WeatherState::label() const {
    switch (kind) {
        case WeatherKind::Clear:
            return "Clear Skies";
        case WeatherKind::Overcast:
            return intensity > 0.22f ? "Heavy Overcast" : "Overcast";
        case WeatherKind::Rain:
            if (intensity > 0.72f) return "Downpour";
            if (intensity > 0.42f) return "Rain";
            return "Light Rain";
        case WeatherKind::Snow:
            if (intensity > 0.72f) return "Blizzard";
            if (intensity > 0.42f) return "Snowfall";
            return "Light Snow";
        case WeatherKind::DustStorm:
            return intensity > 0.60f ? "Dust Storm" : "Blowing Dust";
        case WeatherKind::AshWind:
            return intensity > 0.60f ? "Ash Storm" : "Ash Wind";
    }
    return "Clear Skies";
}

WeatherState evaluatePlanetaryWeather(uint64_t planetSeed, int biomeId, bool hasAtmosphere, double worldClockSec,
                                      double altitudeM) {
    WeatherState s;
    if (!hasAtmosphere || altitudeM >= kWeatherCeilingM) return s;

    const double alt = std::max(0.0, altitudeM);
    const double altFactor = 1.0 - smoothstep(kWeatherFadeStartM, kWeatherCeilingM, alt);
    if (altFactor <= 0.0) return s;

    // Seed-derived cycle parameters (~6 to 10 minute primary weather fronts).
    const uint64_t h1 = splitMix64(planetSeed ^ 0x5745415448455231ULL);
    const uint64_t h2 = splitMix64(h1);
    const uint64_t h3 = splitMix64(h2);
    const uint64_t h4 = splitMix64(h3);
    const uint64_t h5 = splitMix64(h4);
    const uint64_t h6 = splitMix64(h5);

    const double primaryPeriod = 360.0 + 240.0 * unitFromHash(h1);           // 360..600 s (6..10 min)
    const double primaryPhase = kTwoPi * unitFromHash(h2);
    const double secondaryPeriod = primaryPeriod * (0.43 + 0.18 * unitFromHash(h3));
    const double secondaryPhase = kTwoPi * unitFromHash(h4);
    const double windBaseHeading = kTwoPi * unitFromHash(h5);
    const double windDriftPeriod = 420.0 + 360.0 * unitFromHash(h6);

    const double p1 = wrapPhase(worldClockSec, primaryPeriod) + primaryPhase;
    const double p2 = wrapPhase(worldClockSec, secondaryPeriod) + secondaryPhase;
    const double wave = 0.68 * std::sin(p1) + 0.32 * std::sin(p2);  // [-1, 1]
    const double front = clampd(0.5 + 0.5 * wave, 0.0, 1.0);

    // Smoothly map front [0, 1] into Clear -> Overcast -> Biome precipitation.
    constexpr double kOvercastStart = 0.36;
    constexpr double kPrecipStart = 0.50;
    constexpr double kStormPeak = 0.90;

    double rawIntensity = 0.0;
    WeatherKind rawKind = WeatherKind::Clear;
    if (front >= kPrecipStart) {
        rawKind = precipitationForBiome(biomeId);
        rawIntensity = 0.30 + 0.70 * smoothstep(kPrecipStart, kStormPeak, front);
    } else if (front >= kOvercastStart) {
        rawKind = WeatherKind::Overcast;
        rawIntensity = 0.30 * smoothstep(kOvercastStart, kPrecipStart, front);
    }

    const double intensity = clampd(rawIntensity * altFactor, 0.0, 1.0);
    if (intensity < 0.01) {
        s.kind = WeatherKind::Clear;
        s.intensity = 0.0f;
    } else {
        s.kind = rawKind;
        s.intensity = static_cast<float>(intensity);
    }

    // Wind: 2..6 m/s calm breeze ramping up to ~28 m/s in a peak storm, fading smoothly with altitude.
    const double baseBreeze = 2.0 + 4.0 * front;
    const double stormWind = 22.0 * intensity;
    s.windSpeedMs = static_cast<float>(std::max(0.0, (baseBreeze + stormWind) * altFactor));

    double heading = std::fmod(windBaseHeading + 0.6 * std::sin(wrapPhase(worldClockSec, windDriftPeriod)), kTwoPi);
    if (heading < 0.0) heading += kTwoPi;
    s.windHeadingRad = static_cast<float>(heading);

    // Visibility reduction: 1.0 clear down to ~0.45 in heavy dust/ash storm, ~0.55 in rain/snow,
    // continuous across the Overcast -> precipitation boundary.
    const double overcastDrop = 0.14 * std::min(rawIntensity, 0.30);
    const double precipExcess = clampd((rawIntensity - 0.30) / 0.70, 0.0, 1.0);
    double extraDrop = 0.0;
    if (s.kind == WeatherKind::Rain || s.kind == WeatherKind::Snow) {
        extraDrop = 0.408 * precipExcess;
    } else if (s.kind == WeatherKind::DustStorm || s.kind == WeatherKind::AshWind) {
        extraDrop = 0.508 * precipExcess;
    }
    const double visDrop = (s.kind == WeatherKind::Clear) ? 0.0 : (overcastDrop + extraDrop) * altFactor;
    s.visibilityFactor = static_cast<float>(clampd(1.0 - visDrop, 0.35, 1.0));

    // Turbulence: zero in calm/light weather, smoothly ramping during active storms.
    const double turb = (s.kind == WeatherKind::Clear) ? 0.0 : smoothstep(0.20, 1.0, intensity) * altFactor;
    s.turbulence = static_cast<float>(clampd(turb, 0.0, 1.0));

    return s;
}

WeatherAtmosphereParams computeWeatherAtmosphere(const WeatherState& w) {
    WeatherAtmosphereParams out;
    float fogScale = 0.0f;
    float hazeScale = 0.0f;
    bool hasPrecip = false;

    switch (w.kind) {
        case WeatherKind::Clear:
            out.fogTintRgb[0] = 0.58f;
            out.fogTintRgb[1] = 0.62f;
            out.fogTintRgb[2] = 0.68f;
            return out;
        case WeatherKind::Overcast:
            out.fogTintRgb[0] = 0.56f;
            out.fogTintRgb[1] = 0.59f;
            out.fogTintRgb[2] = 0.63f;
            fogScale = 0.45f;
            hazeScale = 0.40f;
            break;
        case WeatherKind::Rain:
            out.fogTintRgb[0] = 0.36f;
            out.fogTintRgb[1] = 0.45f;
            out.fogTintRgb[2] = 0.58f;
            fogScale = 0.85f;
            hazeScale = 0.85f;
            hasPrecip = true;
            break;
        case WeatherKind::Snow:
            out.fogTintRgb[0] = 0.84f;
            out.fogTintRgb[1] = 0.89f;
            out.fogTintRgb[2] = 0.96f;
            fogScale = 0.92f;
            hazeScale = 0.92f;
            hasPrecip = true;
            break;
        case WeatherKind::DustStorm:
            out.fogTintRgb[0] = 0.78f;
            out.fogTintRgb[1] = 0.56f;
            out.fogTintRgb[2] = 0.31f;
            fogScale = 1.00f;
            hazeScale = 1.00f;
            hasPrecip = true;
            break;
        case WeatherKind::AshWind:
            out.fogTintRgb[0] = 0.32f;
            out.fogTintRgb[1] = 0.24f;
            out.fogTintRgb[2] = 0.20f;
            fogScale = 0.96f;
            hazeScale = 0.96f;
            hasPrecip = true;
            break;
    }

    const float intensity = std::clamp(w.intensity, 0.0f, 1.0f);
    if (intensity <= 1e-6f) return out;

    const float visLoss = std::clamp(1.0f - w.visibilityFactor, 0.0f, 1.0f);
    const float visNorm = std::clamp(visLoss / 0.55f, 0.0f, 1.0f);
    const float severity = std::clamp(0.55f * intensity + 0.45f * visNorm, 0.0f, 1.0f);

    out.fogDensityBoost = std::clamp(1.8f * fogScale * (0.35f * severity + 0.65f * severity * severity), 0.0f, 1.8f);
    out.hazeStrength = std::clamp(0.65f * hazeScale * (0.40f * severity + 0.60f * severity * severity), 0.0f, 0.65f);
    out.particleDensity = hasPrecip ? intensity : 0.0f;
    return out;
}

}  // namespace wx
