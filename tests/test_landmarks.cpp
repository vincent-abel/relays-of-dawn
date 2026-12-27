// Unit tests for geological surface landmarks (canyons, impact craters, thermal geysers,
// crystal caverns) and surface fauna behavior state machine (Grazing, Herding, Fleeing, Curious).
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "planet/fauna.h"
#include "planet/landmarks.h"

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

void testLandmarkGenerationAndBiomes() {
    const double radiusM = 3200000.0;
    const dvec3 focus = normalize(dvec3(0.42, 0.25, 0.87));

    // Determinism: identical inputs produce identical landmarks in identical order.
    const auto a = generatePlanetLandmarks(987654321ull, PlanetType::Ice, radiusM, focus, 2600.0);
    const auto b = generatePlanetLandmarks(987654321ull, PlanetType::Ice, radiusM, focus, 2600.0);
    CHECK(!a.empty());
    CHECK(a.size() == b.size());
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        CHECK(a[i].id == b[i].id);
        CHECK(a[i].kind == b[i].kind);
        CHECK(length(a[i].unitDir - b[i].unitDir) < 1e-12);
        CHECK(std::fabs(a[i].radiusM - b[i].radiusM) < 1e-12);
        CHECK(std::fabs(a[i].depthOrHeightM - b[i].depthOrHeightM) < 1e-12);
        CHECK(std::fabs(a[i].cyclePeriodSec - b[i].cyclePeriodSec) < 1e-12);
    }

    // Gas / Ice giants have no surface landmarks.
    CHECK(generatePlanetLandmarks(12345ull, PlanetType::GasGiant, radiusM, focus, 2600.0).empty());
    CHECK(generatePlanetLandmarks(12345ull, PlanetType::IceGiant, radiusM, focus, 2600.0).empty());

    // Biome matching & parameter range validation.
    auto checkBiome = [&](PlanetType type, auto allowedFn) {
        const auto list = generatePlanetLandmarks(424242ull, type, radiusM, focus, 3200.0);
        CHECK(!list.empty());
        for (const SurfaceLandmark& lm : list) {
            CHECK(lm.id != 0);
            CHECK(std::fabs(length(lm.unitDir) - 1.0) < 1e-9);
            CHECK(allowedFn(lm.kind));
            CHECK(std::strlen(lm.label()) > 0);
            if (lm.kind == LandmarkKind::Canyon || lm.kind == LandmarkKind::ImpactCrater) {
                CHECK(lm.radiusM >= 140.0 && lm.radiusM <= 420.0);
                CHECK(lm.cyclePeriodSec == 0.0);
            } else {
                CHECK(lm.radiusM >= 18.0 && lm.radiusM <= 45.0);
                if (lm.kind == LandmarkKind::ThermalGeyser) {
                    CHECK(lm.cyclePeriodSec >= 14.0 && lm.cyclePeriodSec <= 28.0);
                } else {
                    CHECK(lm.cyclePeriodSec == 0.0);
                }
            }
        }
    };

    checkBiome(PlanetType::Barren, [](LandmarkKind k) {
        return k == LandmarkKind::Canyon || k == LandmarkKind::ImpactCrater;
    });
    checkBiome(PlanetType::Desert, [](LandmarkKind k) {
        return k == LandmarkKind::Canyon || k == LandmarkKind::CrystalCavern;
    });
    checkBiome(PlanetType::Ice, [](LandmarkKind k) {
        return k == LandmarkKind::ImpactCrater || k == LandmarkKind::ThermalGeyser || k == LandmarkKind::CrystalCavern;
    });
    checkBiome(PlanetType::Lava, [](LandmarkKind k) {
        return k == LandmarkKind::ThermalGeyser || k == LandmarkKind::CrystalCavern;
    });
    checkBiome(PlanetType::Terran, [](LandmarkKind k) {
        return k == LandmarkKind::ThermalGeyser || k == LandmarkKind::CrystalCavern;
    });

    // Label strings.
    SurfaceLandmark lm;
    lm.kind = LandmarkKind::Canyon;
    CHECK(std::strcmp(lm.label(), "Canyon") == 0);
    lm.kind = LandmarkKind::ImpactCrater;
    CHECK(std::strcmp(lm.label(), "Impact Crater") == 0);
    lm.kind = LandmarkKind::ThermalGeyser;
    CHECK(std::strcmp(lm.label(), "Thermal Geyser") == 0);
    lm.kind = LandmarkKind::CrystalCavern;
    CHECK(std::strcmp(lm.label(), "Crystal Cavern") == 0);
}

void testLandmarkHeightDelta() {
    // 1. Impact Crater: negative bowl in center, positive raised ejecta rim, exact 0 at/beyond radiusM.
    SurfaceLandmark crater;
    crater.id = 777;
    crater.kind = LandmarkKind::ImpactCrater;
    crater.radiusM = 250.0;
    crater.depthOrHeightM = 30.0;

    const double centerH = evaluateLandmarkHeightDelta(crater, 0.0, 0.0);
    const double midBowlH = evaluateLandmarkHeightDelta(crater, 80.0, 0.5);
    const double rimH = evaluateLandmarkHeightDelta(crater, 200.0, 0.0);
    const double edgeH = evaluateLandmarkHeightDelta(crater, 250.0, 0.0);
    const double outsideH = evaluateLandmarkHeightDelta(crater, 310.0, 1.2);
    const double justInsideH = evaluateLandmarkHeightDelta(crater, 249.5, 0.0);

    CHECK(centerH < -20.0);
    CHECK(midBowlH < 0.0);
    CHECK(rimH > 3.0);
    CHECK(edgeH == 0.0);
    CHECK(outsideH == 0.0);
    CHECK(std::fabs(justInsideH) < 0.25);  // smooth zero approach at boundary

    // 2. Canyon: deep gorge along centerline, raised rim walls perpendicular, exact 0 at/beyond radiusM.
    SurfaceLandmark canyon;
    canyon.id = 1800;  // orient = pi
    canyon.kind = LandmarkKind::Canyon;
    canyon.radiusM = 300.0;
    canyon.depthOrHeightM = 36.0;

    const double canyonFloor = evaluateLandmarkHeightDelta(canyon, 0.0, 0.0);
    const double orient = double(canyon.id % 3600) * (kPi / 1800.0);
    const double canyonRim = evaluateLandmarkHeightDelta(canyon, 0.48 * canyon.radiusM, orient + kPi * 0.5);
    const double canyonEdge = evaluateLandmarkHeightDelta(canyon, 300.0, 0.0);
    const double canyonOut = evaluateLandmarkHeightDelta(canyon, 420.0, 0.7);
    const double canyonJustInside = evaluateLandmarkHeightDelta(canyon, 299.5, orient + kPi * 0.5);

    CHECK(canyonFloor < -25.0);
    CHECK(canyonRim > 2.0);
    CHECK(canyonEdge == 0.0);
    CHECK(canyonOut == 0.0);
    CHECK(std::fabs(canyonJustInside) < 0.25);

    // 3. Thermal Geyser & Crystal Cavern: exact 0 outside radiusM.
    SurfaceLandmark geyser;
    geyser.id = 55;
    geyser.kind = LandmarkKind::ThermalGeyser;
    geyser.radiusM = 30.0;
    geyser.depthOrHeightM = 24.0;
    geyser.cyclePeriodSec = 20.0;
    CHECK(evaluateLandmarkHeightDelta(geyser, 30.0, 0.0) == 0.0);
    CHECK(evaluateLandmarkHeightDelta(geyser, 45.0, 0.0) == 0.0);

    SurfaceLandmark cavern;
    cavern.id = 88;
    cavern.kind = LandmarkKind::CrystalCavern;
    cavern.radiusM = 32.0;
    cavern.depthOrHeightM = 12.0;
    CHECK(evaluateLandmarkHeightDelta(cavern, 0.0, 0.0) < 0.0);
    CHECK(evaluateLandmarkHeightDelta(cavern, 32.0, 0.0) == 0.0);
    CHECK(evaluateLandmarkHeightDelta(cavern, 50.0, 0.0) == 0.0);
}

void testGeyserEruption() {
    SurfaceLandmark geyser;
    geyser.id = 12345;
    geyser.kind = LandmarkKind::ThermalGeyser;
    geyser.radiusM = 28.0;
    geyser.depthOrHeightM = 22.0;
    geyser.cyclePeriodSec = 20.0;

    float minVal = 2.0f, maxVal = -1.0f;
    bool hadZero = false, hadActive = false;
    for (int i = 0; i < 200; ++i) {
        const double t = double(i) * 0.2;
        const float v = evaluateGeyserEruption(geyser, t);
        CHECK(v >= 0.0f && v <= 1.0f);
        minVal = std::min(minVal, v);
        maxVal = std::max(maxVal, v);
        if (v == 0.0f) hadZero = true;
        if (v > 0.7f) hadActive = true;
    }
    CHECK(hadZero);
    CHECK(hadActive);
    CHECK(minVal >= 0.0f && maxVal <= 1.0f);

    // Periodicity: t and t + cyclePeriodSec yield identical eruption intensity.
    for (double t : {0.0, 5.5, 13.2, 18.7}) {
        const float v0 = evaluateGeyserEruption(geyser, t);
        const float v1 = evaluateGeyserEruption(geyser, t + geyser.cyclePeriodSec);
        CHECK(std::fabs(v0 - v1) < 1e-5f);
    }

    // Non-geyser landmarks always return 0.0f.
    SurfaceLandmark crater = geyser;
    crater.kind = LandmarkKind::ImpactCrater;
    CHECK(evaluateGeyserEruption(crater, 15.0) == 0.0f);
}

void testFaunaBehaviorStateMachine() {
    // 1. Calm isolated creature stays Grazing.
    FaunaBehaviorInput base;
    base.current = FaunaBehavior::Grazing;
    base.posM = dvec3(0.0, 0.0, 0.0);
    base.forward = dvec3(1.0, 0.0, 0.0);
    const FaunaBehaviorOutput calm = stepFaunaBehavior(base, 0.05);
    CHECK(calm.next == FaunaBehavior::Grazing);
    CHECK(calm.graze > 0.5);
    CHECK(calm.alarm == 0.0);
    CHECK(calm.desiredSpeedMs == 0.0);

    // 2. Sprinting player (> 5.5 m/s) triggers Fleeing away from player.
    FaunaBehaviorInput sprint = base;
    sprint.hasPlayer = true;
    sprint.playerPosM = dvec3(15.0, 0.0, 0.0);
    sprint.playerSpeedMs = 7.2;
    const FaunaBehaviorOutput fleeSprint = stepFaunaBehavior(sprint, 0.05);
    CHECK(fleeSprint.next == FaunaBehavior::Fleeing);
    CHECK(fleeSprint.desiredDir.x < -0.9);  // runs away in -x
    CHECK(fleeSprint.desiredSpeedMs > 5.0);
    CHECK(fleeSprint.alarm > 0.8);
    CHECK(fleeSprint.nextTimerSec > 1.0);

    // 3. Ship landing / parked within 28 m triggers Fleeing away from ship.
    FaunaBehaviorInput shipClose = base;
    shipClose.hasShip = true;
    shipClose.shipPosM = dvec3(0.0, 0.0, 20.0);
    const FaunaBehaviorOutput fleeShip = stepFaunaBehavior(shipClose, 0.05);
    CHECK(fleeShip.next == FaunaBehavior::Fleeing);
    CHECK(fleeShip.desiredDir.z < -0.9);  // runs away in -z
    CHECK(fleeShip.alarm > 0.8);

    // 4. Slow walking player (< 3.0 m/s) at 10..24 m triggers Curious (turns & approaches gently).
    FaunaBehaviorInput slowWalk = base;
    slowWalk.hasPlayer = true;
    slowWalk.playerPosM = dvec3(0.0, 0.0, 18.0);
    slowWalk.playerSpeedMs = 1.8;
    const FaunaBehaviorOutput curiousFar = stepFaunaBehavior(slowWalk, 0.05);
    CHECK(curiousFar.next == FaunaBehavior::Curious);
    CHECK(curiousFar.desiredDir.z > 0.9);  // faces player in +z
    CHECK(curiousFar.desiredSpeedMs > 0.5 && curiousFar.desiredSpeedMs < 3.0);
    CHECK(curiousFar.alarm == 0.0);

    // At 11 m (inside 10..13 m), curious creature pauses attentively rather than crowding player.
    slowWalk.playerPosM = dvec3(0.0, 0.0, 11.0);
    const FaunaBehaviorOutput curiousNear = stepFaunaBehavior(slowWalk, 0.05);
    CHECK(curiousNear.next == FaunaBehavior::Curious);
    CHECK(curiousNear.desiredSpeedMs == 0.0);

    // 5. Herding cohesion: straggler > 18 m from herd centroid steers back toward herd.
    FaunaBehaviorInput straggler = base;
    straggler.herdCount = 4;
    straggler.herdCenterM = dvec3(28.0, 0.0, 0.0);
    straggler.herdHeading = dvec3(1.0, 0.0, 0.0);
    straggler.nearestMateDistM = 20.0;
    straggler.nearestMatePosM = dvec3(20.0, 0.0, 0.0);
    const FaunaBehaviorOutput herdPull = stepFaunaBehavior(straggler, 0.05);
    CHECK(herdPull.next == FaunaBehavior::Herding);
    CHECK(herdPull.desiredDir.x > 0.9);
    CHECK(herdPull.desiredSpeedMs > 0.5);

    // Herding separation: too close (< 6 m) to a mate nudges apart gently.
    FaunaBehaviorInput crowded = base;
    crowded.herdCount = 3;
    crowded.herdCenterM = dvec3(8.0, 0.0, 0.0);
    crowded.herdHeading = dvec3(0.0, 0.0, 1.0);
    crowded.nearestMateDistM = 2.5;
    crowded.nearestMatePosM = dvec3(2.5, 0.0, 0.0);
    const FaunaBehaviorOutput herdPush = stepFaunaBehavior(crowded, 0.05);
    CHECK(herdPush.next == FaunaBehavior::Herding);
    CHECK(herdPush.desiredDir.x < -0.3);  // separates away from mate at +x
    CHECK(herdPush.desiredSpeedMs > 0.5);

    // Comfortable 6..18 m spacing: stays Grazing while gently aligning with herd heading.
    FaunaBehaviorInput comfy = base;
    comfy.herdCount = 4;
    comfy.herdCenterM = dvec3(10.0, 0.0, 0.0);
    comfy.herdHeading = dvec3(0.0, 0.0, 1.0);
    comfy.nearestMateDistM = 9.0;
    comfy.nearestMatePosM = dvec3(9.0, 0.0, 0.0);
    const FaunaBehaviorOutput herdGraze = stepFaunaBehavior(comfy, 0.05);
    CHECK(herdGraze.next == FaunaBehavior::Grazing);
    CHECK(herdGraze.desiredDir.z > 0.1);  // gently aligns toward herd heading
    CHECK(herdGraze.graze > 0.5);
}

}  // namespace

int main() {
    testLandmarkGenerationAndBiomes();
    testLandmarkHeightDelta();
    testGeyserEruption();
    testFaunaBehaviorStateMachine();

    if (failures == 0) std::printf("landmarks: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
