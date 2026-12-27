// Suit thermal/environmental hazards and HabitatPod shelter unit tests.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "galaxy/system.h"
#include "planet/hazards.h"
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

static bool approx(double a, double b, double eps = 1e-4) {
    return std::fabs(a - b) <= eps;
}

static void testSafeWorlds() {
    WeatherState clear{};
    clear.kind = WeatherKind::Clear;
    clear.intensity = 0.0f;

    WeatherState rain{};
    rain.kind = WeatherKind::Rain;
    rain.intensity = 0.8f;

    for (PlanetType t : {PlanetType::Terran, PlanetType::Ocean}) {
        const SurfaceHazard hClear = evaluateSurfaceHazard(t, clear, false, 0);
        CHECK(hClear.kind == HazardKind::None);
        CHECK(hClear.drainPerSec == 0.0f);
        CHECK(approx(hClear.rechargePerSec, 6.0));
        CHECK(!hClear.sheltered);
        CHECK(hClear.label() != nullptr && std::strlen(hClear.label()) > 0);

        const SurfaceHazard hRain = evaluateSurfaceHazard(t, rain, false, 0);
        CHECK(hRain.kind == HazardKind::None);
        CHECK(hRain.drainPerSec == 0.0f);
        CHECK(approx(hRain.rechargePerSec, 6.0));
        CHECK(!hRain.sheltered);
    }

    // Clear desert is mild/safe outdoors.
    const SurfaceHazard desertClear = evaluateSurfaceHazard(PlanetType::Desert, clear, false, 0);
    CHECK(desertClear.kind == HazardKind::None);
    CHECK(desertClear.drainPerSec == 0.0f);
    CHECK(approx(desertClear.rechargePerSec, 6.0));
    CHECK(!desertClear.sheltered);
}

static void testExtremeWorldsAndStorms() {
    WeatherState clear{};
    clear.kind = WeatherKind::Clear;
    clear.intensity = 0.0f;

    // Lava: ExtremeHeat outdoors, stronger during AshWind.
    WeatherState ashStorm{};
    ashStorm.kind = WeatherKind::AshWind;
    ashStorm.intensity = 0.9f;
    const SurfaceHazard lavaClear = evaluateSurfaceHazard(PlanetType::Lava, clear, false, 0);
    const SurfaceHazard lavaStorm = evaluateSurfaceHazard(PlanetType::Lava, ashStorm, false, 0);
    CHECK(lavaClear.kind == HazardKind::ExtremeHeat);
    CHECK(lavaClear.drainPerSec > 0.0f);
    CHECK(lavaClear.rechargePerSec == 0.0f);
    CHECK(std::strcmp(lavaClear.label(), "Thermal Hazard") == 0);
    CHECK(lavaStorm.kind == HazardKind::ExtremeHeat);
    CHECK(lavaStorm.drainPerSec > lavaClear.drainPerSec);
    CHECK(lavaStorm.drainPerSec <= 5.5f + 1e-4f);

    // Ice: CryoFreeze outdoors, stronger during Snow/blizzard.
    WeatherState blizzard{};
    blizzard.kind = WeatherKind::Snow;
    blizzard.intensity = 0.85f;
    const SurfaceHazard iceClear = evaluateSurfaceHazard(PlanetType::Ice, clear, false, 0);
    const SurfaceHazard iceBlizzard = evaluateSurfaceHazard(PlanetType::Ice, blizzard, false, 0);
    CHECK(iceClear.kind == HazardKind::CryoFreeze);
    CHECK(iceClear.drainPerSec > 0.0f);
    CHECK(iceClear.rechargePerSec == 0.0f);
    CHECK(std::strcmp(iceClear.label(), "Cryo Freeze") == 0);
    CHECK(iceBlizzard.kind == HazardKind::CryoFreeze);
    CHECK(iceBlizzard.drainPerSec > iceClear.drainPerSec);

    // Desert: DustAbrasion during DustStorm.
    WeatherState dustStorm{};
    dustStorm.kind = WeatherKind::DustStorm;
    dustStorm.intensity = 0.75f;
    const SurfaceHazard desertStorm = evaluateSurfaceHazard(PlanetType::Desert, dustStorm, false, 0);
    CHECK(desertStorm.kind == HazardKind::DustAbrasion);
    CHECK(desertStorm.drainPerSec > 0.0f);
    CHECK(desertStorm.rechargePerSec == 0.0f);
    CHECK(std::strcmp(desertStorm.label(), "Abrasive Storm") == 0);
}

static void testSuitUpgradeMitigation() {
    WeatherState ashStorm{};
    ashStorm.kind = WeatherKind::AshWind;
    ashStorm.intensity = 1.0f;

    const SurfaceHazard t0 = evaluateSurfaceHazard(PlanetType::Lava, ashStorm, false, 0);
    const SurfaceHazard t2 = evaluateSurfaceHazard(PlanetType::Lava, ashStorm, false, 2);
    const SurfaceHazard t5 = evaluateSurfaceHazard(PlanetType::Lava, ashStorm, false, 5);
    const SurfaceHazard t99 = evaluateSurfaceHazard(PlanetType::Lava, ashStorm, false, 99);
    const SurfaceHazard tNeg = evaluateSurfaceHazard(PlanetType::Lava, ashStorm, false, -3);

    CHECK(t0.drainPerSec > t2.drainPerSec);
    CHECK(t2.drainPerSec > t5.drainPerSec);
    // Tier 5 reduces drain by 40% (multiplier = 0.60).
    CHECK(approx(t5.drainPerSec, t0.drainPerSec * 0.60, 1e-3));
    // Clamping outside [0, 5].
    CHECK(approx(t99.drainPerSec, t5.drainPerSec));
    CHECK(approx(tNeg.drainPerSec, t0.drainPerSec));
}

static void testShelterOverridesAllHazards() {
    WeatherState severe{};
    severe.kind = WeatherKind::AshWind;
    severe.intensity = 1.0f;

    const PlanetType allTypes[] = {
        PlanetType::Lava, PlanetType::Barren, PlanetType::Desert, PlanetType::Terran,
        PlanetType::Ocean, PlanetType::Ice, PlanetType::GasGiant, PlanetType::IceGiant,
    };
    for (PlanetType t : allTypes) {
        const SurfaceHazard h = evaluateSurfaceHazard(t, severe, true, 0);
        CHECK(h.sheltered);
        CHECK(h.kind == HazardKind::None);
        CHECK(h.drainPerSec == 0.0f);
        CHECK(approx(h.rechargePerSec, 18.0));
        CHECK(std::strcmp(h.label(), "Sheltered") == 0);
    }
}

static void testStepSuitShield() {
    // Draining to depletion triggers Emergency Recall (returns true at 0%).
    SurfaceHazard drain{};
    drain.kind = HazardKind::ExtremeHeat;
    drain.drainPerSec = 5.0f;
    drain.rechargePerSec = 0.0f;

    double shield = 100.0;
    CHECK(!stepSuitShield(shield, drain, 10.0));
    CHECK(approx(shield, 50.0));

    CHECK(!stepSuitShield(shield, drain, 9.0));
    CHECK(approx(shield, 5.0));

    // Depletes and clamps at 0.0.
    CHECK(stepSuitShield(shield, drain, 2.0));
    CHECK(approx(shield, 0.0));

    // Sheltered recharge brings shield back up and clamps at 100.0.
    const SurfaceHazard sheltered = evaluateSurfaceHazard(PlanetType::Lava, WeatherState{}, true, 0);
    CHECK(!stepSuitShield(shield, sheltered, 2.0));
    CHECK(approx(shield, 36.0));

    CHECK(!stepSuitShield(shield, sheltered, 10.0));
    CHECK(approx(shield, 100.0));

    // Zero or negative dt preserves bounds without modifying valid shield.
    double s = 64.0;
    CHECK(!stepSuitShield(s, drain, 0.0));
    CHECK(approx(s, 64.0));
    CHECK(!stepSuitShield(s, drain, -5.0));
    CHECK(approx(s, 64.0));

    // Out-of-range initial values clamp cleanly.
    double over = 150.0;
    CHECK(!stepSuitShield(over, sheltered, 0.0));
    CHECK(approx(over, 100.0));

    double under = -10.0;
    CHECK(stepSuitShield(under, drain, 0.0));
    CHECK(approx(under, 0.0));
}

int main() {
    testSafeWorlds();
    testExtremeWorldsAndStorms();
    testSuitUpgradeMitigation();
    testShelterOverridesAllHazards();
    testStepSuitShield();
    if (failures == 0) std::printf("hazards: ok\n");
    return failures == 0 ? 0 : 1;
}
