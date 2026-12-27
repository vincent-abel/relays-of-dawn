// Unit tests for traversable Space Wormholes: determinism, distribution rate,
// Crockford Base32 codes (WH-XXXX-XXXX), safe orbital placement, destination range,
// probe triangulation, and first-traversal persistence.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "galaxy/galaxy.h"
#include "galaxy/real_stars.h"
#include "galaxy/system.h"
#include "galaxy/universe.h"
#include "scan/probes.h"
#include "world/wormholes.h"

using namespace wx;

namespace {

int gFailures = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            ++gFailures;                                                                 \
        }                                                                                \
    } while (0)

void testCodeFormatAndValidation() {
    for (uint64_t id = 1; id <= 64; ++id) {
        const std::string code = formatWormholeCode(id * 0x9E3779B97F4A7C15ull);
        CHECK(isValidWormholeCode(code));
        CHECK(code.size() == 12);
        CHECK(code.substr(0, 3) == "WH-");
        CHECK(code[7] == '-');
        // Must never emit excluded Crockford letters I, L, O, U.
        CHECK(code.find('I') == std::string::npos);
        CHECK(code.find('L') == std::string::npos);
        CHECK(code.find('O') == std::string::npos);
        CHECK(code.find('U') == std::string::npos);
    }

    // Invalid codes must be rejected.
    CHECK(!isValidWormholeCode(""));
    CHECK(!isValidWormholeCode("WH-1234-567"));
    CHECK(!isValidWormholeCode("WH-1234-56789"));
    CHECK(!isValidWormholeCode("XY-1234-5678"));
    CHECK(!isValidWormholeCode("WH-1234_5678"));
    CHECK(!isValidWormholeCode("WH-123I-5678"));
    CHECK(!isValidWormholeCode("WH-123L-5678"));
    CHECK(!isValidWormholeCode("WH-123O-5678"));
    CHECK(!isValidWormholeCode("WH-123U-5678"));
    CHECK(!isValidWormholeCode("wh-1234-5678"));
}

void testDeterminismAndSolDiscovery() {
    const uint64_t seed = 42;
    const Universe universe(seed);
    const Galaxy galaxy(universe.home().params);

    const std::vector<Star> solCellStars = galaxy.generateCell(kSolCell);
    CHECK(solCellStars.size() >= 2);

    // Sol and its immediate neighbour in kSolCell are guaranteed to host Space Wormholes.
    for (uint32_t idx = 0; idx < 2 && idx < solCellStars.size(); ++idx) {
        const StarId id{kSolCell, idx};
        const StarRecord rec{id, solCellStars[idx], Galaxy::starPosition(kSolCell, solCellStars[idx]), galaxy.starName(id)};

        const auto wh1 = spaceWormholeInSystem(seed, rec, galaxy);
        const auto wh2 = spaceWormholeInSystem(seed, rec, galaxy);
        CHECK(wh1.has_value());
        CHECK(wh2.has_value());
        if (!wh1 || !wh2) continue;

        // Strict determinism across repeated calls.
        CHECK(wh1->pairId != 0);
        CHECK(wh1->pairId == wh2->pairId);
        CHECK(wh1->code == wh2->code);
        CHECK(isValidWormholeCode(wh1->code));
        CHECK(length(wh1->localPosM - wh2->localPosM) < 1e-6);
        CHECK(wh1->radiusM == kSpaceWormholeVisualRadiusM);
        CHECK(wh1->captureRadiusM == kSpaceWormholeCaptureRadiusM);
        CHECK(wh1->captureRadiusM > wh1->radiusM);
        CHECK(wh1->destStarId == wh2->destStarId);
        CHECK(wh1->destGalaxy == wh2->destGalaxy);
        CHECK(length(wh1->destSystemPosLy - wh2->destSystemPosLy) < 1e-9);
        CHECK(wh1->destName == wh2->destName);
        CHECK(!wh1->destName.empty());
        CHECK(!(wh1->destStarId == id));

        // Destination must lie 80-450 Ly away in the galaxy.
        const double distLy = length(wh1->destSystemPosLy - rec.posLy);
        CHECK(distLy >= kSpaceWormholeMinDestLy - 1e-6);
        CHECK(distLy <= kSpaceWormholeMaxDestLy + 1e-6);

        // Safe non-overlapping orbital distance from star (> 2.0 AU) and clear of ecliptic planets.
        const double distAu = length(wh1->localPosM) / (kAuKm * 1000.0);
        const double elevAu = std::abs(wh1->localPosM.y) / (kAuKm * 1000.0);
        CHECK(distAu >= 2.0 && distAu <= 6.0);
        CHECK(elevAu >= 0.4);
    }

    // Central supermassive black hole must never host a Space Wormhole.
    const CellKey bhCell{kLevels - 1, 0, 0, 0};
    const std::vector<Star> bhStars = galaxy.generateCell(bhCell);
    if (!bhStars.empty()) {
        const StarId bhId{bhCell, 0};
        const StarRecord bhRec{bhId, bhStars[0], Galaxy::starPosition(bhCell, bhStars[0]), galaxy.starName(bhId)};
        CHECK(!spaceWormholeInSystem(seed, bhRec, galaxy).has_value());
    }
}

void testDistributionAndSafePlacement() {
    const uint64_t seed = 1337;
    const Universe universe(seed);
    const Galaxy galaxy(universe.home().params);

    int sampled = 0;
    int hosted = 0;
    constexpr int kTargetSamples = 250;

    for (int dz = -6; dz <= 6 && sampled < kTargetSamples; ++dz) {
        for (int dx = -6; dx <= 6 && sampled < kTargetSamples; ++dx) {
            const CellKey cell{1, kSolCell.x + dx + 20, 0, kSolCell.z + dz + 20};
            if (!galaxy.cellInsideGalaxy(cell)) continue;
            const std::vector<Star> stars = galaxy.generateCell(cell);
            for (uint32_t i = 0; i < stars.size() && sampled < kTargetSamples; ++i) {
                const StarId id{cell, i};
                if (stars[i].cls == StarClass::BlackHole || galaxy.isCentralBlackHole(id)) continue;
                const dvec3 posLy = Galaxy::starPosition(cell, stars[i]);
                const StarRecord rec{id, stars[i], posLy, galaxy.starName(id)};
                ++sampled;

                const auto wh = spaceWormholeInSystem(seed, rec, galaxy);
                if (!wh) continue;
                ++hosted;

                CHECK(wh->pairId != 0);
                CHECK(isValidWormholeCode(wh->code));
                CHECK(!(wh->destStarId == id));
                CHECK(!wh->destName.empty());

                const double distLy = length(wh->destSystemPosLy - posLy);
                CHECK(distLy >= kSpaceWormholeMinDestLy - 1e-6);
                CHECK(distLy <= kSpaceWormholeMaxDestLy + 1e-6);

                const double orbitAu = length(wh->localPosM) / (kAuKm * 1000.0);
                CHECK(orbitAu >= 2.0 && orbitAu <= 6.0);
                CHECK(std::abs(wh->localPosM.y) > 0.4 * kAuKm * 1000.0);
            }
        }
    }

    const double rate = sampled > 0 ? (100.0 * double(hosted) / double(sampled)) : 0.0;
    std::printf("space wormholes: %d / %d stars (%.1f%%)\n", hosted, sampled, rate);
    CHECK(sampled == kTargetSamples);
    // Expected ~10% rate; verify comfortably within 5%-15%.
    CHECK(rate >= 5.0 && rate <= 15.0);
}

void testProbeDetectionRevealsCode() {
    const uint64_t seed = 42;
    const Universe universe(seed);
    const Galaxy galaxy(universe.home().params);

    // Sol's immediate neighbour in kSolCell gets a free-floating SpaceWormhole via generateSystem.
    const std::vector<Star> solCellStars = galaxy.generateCell(kSolCell);
    CHECK(solCellStars.size() >= 2);
    const StarId id{kSolCell, 1};
    const StarSystem sys = generateSystem(galaxy, id, solCellStars[1]);
    CHECK(sys.wormhole.has_value());
    if (!sys.wormhole) return;

    CHECK(sys.wormhole->spaceWormhole);
    CHECK(isValidWormholeCode(sys.wormhole->code));
    CHECK(std::abs(sys.wormhole->radiusKm - kSpaceWormholeVisualRadiusM / 1000.0) < 1e-6);
    CHECK(std::abs(sys.wormhole->captureRadiusKm - kSpaceWormholeCaptureRadiusM / 1000.0) < 1e-6);

    const std::vector<Signature> sigs = systemSignatures(sys, {}, kEarthPlanetKey);
    bool foundSig = false;
    Signature whSig;
    for (const Signature& s : sigs) {
        if (s.category == SignatureCategory::Wormhole) {
            foundSig = true;
            whSig = s;
        }
    }
    CHECK(foundSig);
    CHECK(whSig.kind == SignatureKind::Wormhole);
    CHECK(whSig.band == SignalBand::Gravitic);
    CHECK(whSig.code == sys.wormhole->code);

    ProbeScanner scanner;
    const int lastStep = scanStepCount(ScanScale::System) - 1;
    const std::vector<ScanResult> results =
        scanner.scan({Formation::Pinpoint8, whSig.pos, lastStep}, ScanScale::System, sigs);
    bool locked = false;
    for (const ScanResult& r : results) {
        if (r.sig.category == SignatureCategory::Wormhole) {
            CHECK(r.lockPct == 100);
            const std::string label = scanResultLabel(r, {});
            CHECK(label.find(sys.wormhole->code) != std::string::npos);
            CHECK(label.find(sys.wormhole->destName) != std::string::npos);
            locked = true;
        }
    }
    CHECK(locked);
}

}  // namespace

int main() {
    testCodeFormatAndValidation();
    testDeterminismAndSolDiscovery();
    testDistributionAndSafePlacement();
    testProbeDetectionRevealsCode();
    if (gFailures > 0) {
        std::fprintf(stderr, "test_wormholes: %d failure(s)\n", gFailures);
        return 1;
    }
    std::printf("test_wormholes: all checks passed\n");
    return 0;
}
