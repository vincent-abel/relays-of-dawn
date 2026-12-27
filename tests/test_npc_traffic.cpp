// Unit tests for ambient NPC freighter traffic & automated outpost trade links (world/npc_traffic.h).
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "build/outpost_ops.h"
#include "galaxy/galaxy.h"
#include "galaxy/real_stars.h"
#include "galaxy/system.h"
#include "galaxy/universe.h"
#include "game/progress.h"
#include "test_dirs.h"
#include "world/npc_traffic.h"

using namespace wx;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

namespace {

StarSystem makeSolSystem() {
    Universe u(42);
    const Galaxy galaxy(u.home().params);
    const std::vector<Star> cell = galaxy.generateCell(kSolCell);
    CHECK(!cell.empty());
    return generateSystem(galaxy, kSolStarId, cell[0], false);
}

StarSystem makeSyntheticSystem(uint64_t index, bool withSettlement, bool withGate) {
    StarSystem sys;
    sys.id = StarId{CellKey{1, 10, 2, -3}, uint32_t(index)};
    sys.name = "TestSystem-" + std::to_string(index);
    sys.star.cls = StarClass::G;
    sys.star.lum = 1.0f;
    sys.star.mass = 1.0f;
    sys.star.temp = 5778.0f;

    Planet p;
    p.index = 0;
    p.name = sys.name + " b";
    p.seed = 0x123456789ull + index;
    p.type = withSettlement ? PlanetType::Terran : PlanetType::Barren;
    p.orbitAu = 1.0;
    p.radiusKm = 6371.0;
    p.tempK = withSettlement ? 288.0 : 120.0;
    p.atmosphere = withSettlement;
    p.gate = withGate;
    p.city = withSettlement;
    p.posKm = {kAuKm, 0.0, 0.0};
    sys.planets.push_back(p);
    return sys;
}

void testDeterministicGeneration() {
    const StarSystem sol = makeSolSystem();
    const std::vector<NpcFreighterRoute> solA = generateSystemNpcTraffic(sol, 0);
    const std::vector<NpcFreighterRoute> solB = generateSystemNpcTraffic(sol, 0);

    CHECK(solA.size() >= 2 && solA.size() <= 5);
    CHECK(solA.size() == solB.size());
    for (size_t i = 0; i < solA.size(); ++i) {
        CHECK(solA[i].id == solB[i].id);
        CHECK(solA[i].callsign == solB[i].callsign);
        CHECK(solA[i].callsign.rfind("SOL-FREIGHT ", 0) == 0);
        CHECK(solA[i].periodSec >= 240.0 && solA[i].periodSec <= 540.0);
        CHECK(solA[i].phaseOffset >= 0.0 && solA[i].phaseOffset < 1.0);
        CHECK(solA[i].shipDesign <= 2);
        CHECK(solA[i].liveryId <= 5);
        CHECK(!solA[i].isAutomatedPlayerLink);
        CHECK(length(solA[i].toPosM - solA[i].fromPosM) > 10000.0);
    }

    // Inhabited city system gets 2..5 ambient routes.
    const StarSystem inhabited = makeSyntheticSystem(7, true, true);
    const std::vector<NpcFreighterRoute> inhRoutes = generateSystemNpcTraffic(inhabited, 0);
    CHECK(inhRoutes.size() >= 2 && inhRoutes.size() <= 5);
    for (const NpcFreighterRoute& r : inhRoutes) {
        CHECK(!r.isAutomatedPlayerLink);
        CHECK(!r.callsign.empty());
    }

    // Barren uninhabited system gets 0 ambient routes when no automated links exist.
    const StarSystem barren = makeSyntheticSystem(99, false, false);
    const std::vector<NpcFreighterRoute> emptyRoutes = generateSystemNpcTraffic(barren, 0);
    CHECK(emptyRoutes.empty());

    // Adding active automated player links spawns dedicated OUTPOST-SHUTTLE routes.
    const std::vector<NpcFreighterRoute> linkedBarren = generateSystemNpcTraffic(barren, 2);
    CHECK(linkedBarren.size() == 2);
    CHECK(linkedBarren[0].isAutomatedPlayerLink);
    CHECK(linkedBarren[1].isAutomatedPlayerLink);
    CHECK(linkedBarren[0].callsign == "OUTPOST-SHUTTLE 01");
    CHECK(linkedBarren[1].callsign == "OUTPOST-SHUTTLE 02");

    // Sol + 1 automated link appends 1 shuttle on top of ambient traffic.
    const std::vector<NpcFreighterRoute> solWithLink = generateSystemNpcTraffic(sol, 1);
    CHECK(solWithLink.size() == solA.size() + 1);
    CHECK(solWithLink.back().isAutomatedPlayerLink);
    CHECK(solWithLink.back().callsign == "OUTPOST-SHUTTLE 01");
}

void testPoseEvaluationContinuityAndTurnaround() {
    NpcFreighterRoute route;
    route.id = 42;
    route.callsign = "DAWN-TRADER 04";
    route.fromPosM = {1000000.0, 200000.0, -500000.0};
    route.toPosM = {1120000.0, 240000.0, -440000.0};
    route.periodSec = 300.0;
    route.phaseOffset = 0.0;

    // Exact endpoint arrival at t = 0 and t = T/2, and wrap-around at t = T.
    const NpcFreighterPose p0 = evaluateFreighterPose(route, 0.0);
    const NpcFreighterPose pQuarter = evaluateFreighterPose(route, 75.0);
    const NpcFreighterPose pHalf = evaluateFreighterPose(route, 150.0);
    const NpcFreighterPose pThreeQuarter = evaluateFreighterPose(route, 225.0);
    const NpcFreighterPose pFull = evaluateFreighterPose(route, 300.0);

    CHECK(length(p0.posM - route.fromPosM) < 1e-6);
    CHECK(length(pHalf.posM - route.toPosM) < 1e-6);
    CHECK(length(pFull.posM - route.fromPosM) < 1e-6);

    // Smooth deceleration at endpoints compared to mid-transit cruise speed.
    CHECK(p0.speedMs > 0.0 && p0.speedMs < pQuarter.speedMs * 0.35);
    CHECK(pHalf.speedMs > 0.0 && pHalf.speedMs < pQuarter.speedMs * 0.35);
    CHECK(std::fabs(pQuarter.speedMs - pThreeQuarter.speedMs) < 1e-6);

    // Outbound vs return headings are opposite at mid-transit.
    CHECK(dot(pQuarter.forwardDir, pThreeQuarter.forwardDir) < -0.99);

    // Sample full cycle + wrap boundary for continuity and unit orthogonal basis.
    const double dt = 0.5;
    NpcFreighterPose prev = evaluateFreighterPose(route, -2.0);
    for (int step = 1; step <= 620; ++step) {
        const double t = -2.0 + step * dt;
        const NpcFreighterPose cur = evaluateFreighterPose(route, t);

        CHECK(std::isfinite(cur.posM.x) && std::isfinite(cur.posM.y) && std::isfinite(cur.posM.z));
        CHECK(std::fabs(length(cur.forwardDir) - 1.0) < 1e-9);
        CHECK(std::fabs(length(cur.upDir) - 1.0) < 1e-9);
        CHECK(std::fabs(dot(cur.forwardDir, cur.upDir)) < 1e-9);
        CHECK(cur.speedMs >= 0.0 && std::isfinite(cur.speedMs));

        // Position step matches instantaneous velocity within reasonable bound (continuity).
        const double moved = length(cur.posM - prev.posM);
        const double maxExpected = std::max(cur.speedMs, prev.speedMs) * dt * 1.15 + 1.0;
        CHECK(moved <= maxExpected);

        // Direction changes smoothly without sudden flips.
        CHECK(dot(cur.forwardDir, prev.forwardDir) > 0.90);
        prev = cur;
    }

    // Degenerate zero-length route must remain finite and unit-length.
    NpcFreighterRoute degen = route;
    degen.toPosM = degen.fromPosM;
    const NpcFreighterPose dp = evaluateFreighterPose(degen, 12.3);
    CHECK(length(dp.posM - degen.fromPosM) < 1e-9);
    CHECK(std::fabs(length(dp.forwardDir) - 1.0) < 1e-9);
    CHECK(std::fabs(length(dp.upDir) - 1.0) < 1e-9);
    CHECK(dp.speedMs == 0.0);
}

void testAutomatedLinkEligibilityAndConstants() {
    CHECK(kAutomatedTradeLinkCost == 500);
    CHECK(std::fabs(kAutomatedTradeLinkYieldBonus - 1.40) < 1e-9);

    const build::OutpostCapabilities none = build::capabilitiesFromCounts(0, 0, 0, 0, 0);
    const build::OutpostCapabilities padOnly = build::capabilitiesFromCounts(1, 0, 0, 1, 0);
    const build::OutpostCapabilities beaconOnly = build::capabilitiesFromCounts(1, 0, 0, 0, 1);
    const build::OutpostCapabilities both = build::capabilitiesFromCounts(2, 0, 0, 1, 1);
    const build::OutpostCapabilities multi = build::capabilitiesFromCounts(5, 1, 1, 2, 1);

    CHECK(!canEstablishAutomatedLink(none));
    CHECK(!canEstablishAutomatedLink(padOnly));
    CHECK(!canEstablishAutomatedLink(beaconOnly));
    CHECK(canEstablishAutomatedLink(both));
    CHECK(canEstablishAutomatedLink(multi));
}

void testProgressPersistenceRoundTrip() {
    const std::filesystem::path dir = testDirectory("npc_traffic");
    const std::filesystem::path file = dir / "progress.txt";
    std::error_code ec;
    std::filesystem::remove(file, ec);

    const PlanetKey hub{{0, 0, 0}, kSolStarId, 2};
    const PlanetKey linkA{{0, 0, 0}, kSolStarId, 3};
    const PlanetKey linkB{{1, -2, 3}, StarId{CellKey{1, 4, 5, 6}, 2}, 1};

    {
        Progress p;
        p.useFile(file.string());
        p.follow(12345, hub);
        p.here().automatedLinks.insert(linkA);
        p.here().automatedLinks.insert(linkB);
        p.touch();
        std::string err;
        CHECK(p.save(err, 1000));
    }
    {
        Progress p;
        p.useFile(file.string());
        p.follow(12345, hub);
        CHECK(p.here().automatedLinks.size() == 2);
        CHECK(p.here().automatedLinks.count(linkA) == 1);
        CHECK(p.here().automatedLinks.count(linkB) == 1);
        CHECK(p.here().automatedLinks.count(hub) == 0);
    }

    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    testDeterministicGeneration();
    testPoseEvaluationContinuityAndTurnaround();
    testAutomatedLinkEligibilityAndConstants();
    testProgressPersistenceRoundTrip();
    if (failures > 0) {
        std::printf("%d failure(s) in test_npc_traffic\n", failures);
        return 1;
    }
    std::printf("test_npc_traffic: all checks passed\n");
    return 0;
}
