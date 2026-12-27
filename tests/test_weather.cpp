// Dynamic planetary weather: airless/space invariants, determinism, biome precipitation mapping,
// smooth altitude falloff, and bounds/continuity over full weather cycles.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/math.h"
#include "galaxy/system.h"
#include "planet/weather.h"

using namespace wx;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static void testAirlessAndSpace() {
    const PlanetType biomes[] = {
        PlanetType::Lava, PlanetType::Barren, PlanetType::Desert, PlanetType::Terran,
        PlanetType::Ocean, PlanetType::Ice, PlanetType::GasGiant, PlanetType::IceGiant,
    };
    for (PlanetType b : biomes) {
        for (double t = 0.0; t <= 720.0; t += 45.0) {
            // Airless planet at surface.
            const WeatherState airless = evaluatePlanetaryWeather(0x123456789abcdef0ULL, static_cast<int>(b), false, t, 0.0);
            CHECK(airless.kind == WeatherKind::Clear);
            CHECK(airless.intensity == 0.0f);
            CHECK(airless.windSpeedMs == 0.0f);
            CHECK(airless.turbulence == 0.0f);
            CHECK(airless.visibilityFactor == 1.0f);
            CHECK(airless.label() != nullptr && std::strlen(airless.label()) > 0);

            // Atmospheric planet in space / above ceiling.
            for (double alt : {12000.0, 12001.0, 25000.0, 500000.0}) {
                const WeatherState space = evaluatePlanetaryWeather(0x123456789abcdef0ULL, static_cast<int>(b), true, t, alt);
                CHECK(space.kind == WeatherKind::Clear);
                CHECK(space.intensity == 0.0f);
                CHECK(space.windSpeedMs == 0.0f);
                CHECK(space.turbulence == 0.0f);
                CHECK(space.visibilityFactor == 1.0f);
            }
        }
    }
}

static void testDeterminism() {
    const uint64_t seeds[] = {0ULL, 1ULL, 42ULL, 0xdeadbeefcafebabeULL, 0xfedcba9876543210ULL};
    const double times[] = {-500.0, 0.0, 123.456, 3600.0, 987654.25};
    for (uint64_t seed : seeds) {
        for (int b = 0; b <= static_cast<int>(PlanetType::IceGiant); ++b) {
            for (double t : times) {
                const WeatherState a = evaluatePlanetaryWeather(seed, b, true, t, 250.0);
                const WeatherState c = evaluatePlanetaryWeather(seed, b, true, t, 250.0);
                CHECK(a.kind == c.kind);
                CHECK(a.intensity == c.intensity);
                CHECK(a.windSpeedMs == c.windSpeedMs);
                CHECK(a.windHeadingRad == c.windHeadingRad);
                CHECK(a.visibilityFactor == c.visibilityFactor);
                CHECK(a.turbulence == c.turbulence);
                CHECK(std::strcmp(a.label(), c.label()) == 0);
            }
        }
    }
}

static void testBiomeMapping() {
    struct Case {
        PlanetType biome;
        WeatherKind expectedPrecip;
    };
    const Case cases[] = {
        {PlanetType::Terran, WeatherKind::Rain},
        {PlanetType::Ocean, WeatherKind::Rain},
        {PlanetType::Ice, WeatherKind::Snow},
        {PlanetType::Desert, WeatherKind::DustStorm},
        {PlanetType::Barren, WeatherKind::DustStorm},
        {PlanetType::Lava, WeatherKind::AshWind},
    };
    const uint64_t seeds[] = {17ULL, 99991ULL, 0x7a3f1c8e2b4d6091ULL};
    for (uint64_t seed : seeds) {
        for (const Case& tc : cases) {
            bool sawClear = false;
            bool sawPrecip = false;
            bool sawWrongPrecip = false;
            for (double t = 0.0; t <= 720.0; t += 3.0) {
                const WeatherState w = evaluatePlanetaryWeather(seed, static_cast<int>(tc.biome), true, t, 10.0);
                if (w.kind == WeatherKind::Clear) sawClear = true;
                else if (w.kind == tc.expectedPrecip) sawPrecip = true;
                else if (w.kind != WeatherKind::Overcast) sawWrongPrecip = true;
            }
            CHECK(sawClear);
            CHECK(sawPrecip);
            CHECK(!sawWrongPrecip);
        }
    }
}

static void testBoundsSmoothnessAndAltitudeFade() {
    const uint64_t seed = 0x42424242abcdef01ULL;
    const int biome = static_cast<int>(PlanetType::Desert);
    double stormTime = -1.0;
    WeatherState prev = evaluatePlanetaryWeather(seed, biome, true, 0.0, 50.0);

    for (int sec = 0; sec <= 720; ++sec) {
        const WeatherState w = evaluatePlanetaryWeather(seed, biome, true, static_cast<double>(sec), 50.0);
        CHECK(w.intensity >= 0.0f && w.intensity <= 1.0f);
        CHECK(w.visibilityFactor >= 0.35f && w.visibilityFactor <= 1.0f);
        CHECK(w.windSpeedMs >= 0.0f);
        CHECK(w.turbulence >= 0.0f && w.turbulence <= 1.0f);
        CHECK(w.windHeadingRad >= 0.0f && w.windHeadingRad <= static_cast<float>(2.0 * kPi + 1e-4));
        CHECK(w.label() != nullptr && std::strlen(w.label()) > 0);
        if (sec > 0) {
            CHECK(std::fabs(w.intensity - prev.intensity) < 0.05f);
            CHECK(std::fabs(w.visibilityFactor - prev.visibilityFactor) < 0.05f);
        }
        if (stormTime < 0.0 && w.kind == WeatherKind::DustStorm && w.intensity > 0.65f) {
            stormTime = static_cast<double>(sec);
        }
        prev = w;
    }

    CHECK(stormTime >= 0.0);
    if (stormTime >= 0.0) {
        const WeatherState low = evaluatePlanetaryWeather(seed, biome, true, stormTime, 100.0);
        const WeatherState mid = evaluatePlanetaryWeather(seed, biome, true, stormTime, 9000.0);
        const WeatherState high = evaluatePlanetaryWeather(seed, biome, true, stormTime, 12500.0);
        CHECK(low.intensity > mid.intensity);
        CHECK(mid.intensity > high.intensity);
        CHECK(low.windSpeedMs > mid.windSpeedMs);
        CHECK(high.kind == WeatherKind::Clear && high.intensity == 0.0f && high.turbulence == 0.0f);
    }
}

int main() {
    testAirlessAndSpace();
    testDeterminism();
    testBiomeMapping();
    testBoundsSmoothnessAndAltitudeFade();
    if (failures == 0) std::printf("weather: ok\n");
    return failures == 0 ? 0 : 1;
}
