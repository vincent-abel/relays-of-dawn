// Dynamic moons, orbital motion, and solar eclipse geometry tests.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "galaxy/galaxy.h"
#include "galaxy/orbits.h"
#include "galaxy/real_stars.h"
#include "galaxy/system.h"
#include "galaxy/universe.h"

using namespace wx;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static bool sameMoon(const MoonBody& a, const MoonBody& b) {
    return a.name == b.name && a.parentPlanetIndex == b.parentPlanetIndex && a.orbitRadiusM == b.orbitRadiusM &&
           a.orbitPeriodSec == b.orbitPeriodSec && a.inclinationRad == b.inclinationRad &&
           a.initialPhaseRad == b.initialPhaseRad && a.radiusM == b.radiusM && a.albedoRgb == b.albedoRgb &&
           a.seed == b.seed;
}

int main() {
    // 1. Sol curated moons: Luna, Io, Europa, Ganymede, Enceladus, Titan.
    {
        const Universe u(0);
        const Galaxy mw(u.home().params);
        const std::vector<Star> solCell = mw.generateCell(kSolStarId.cell);
        CHECK(kSolStarId.index < solCell.size());
        const StarSystem sol = generateSystem(mw, kSolStarId, solCell[kSolStarId.index]);
        CHECK(sol.name == "Sol");

        const std::vector<MoonBody> m1 = generateSystemMoons(sol);
        const std::vector<MoonBody> m2 = generateSystemMoons(sol);
        CHECK(m1.size() == m2.size());
        for (size_t i = 0; i < m1.size() && i < m2.size(); ++i) {
            CHECK(sameMoon(m1[i], m2[i]));
        }

        std::set<std::string> names;
        for (const MoonBody& m : m1) {
            names.insert(m.name);
            CHECK(m.parentPlanetIndex >= 0 && size_t(m.parentPlanetIndex) < sol.planets.size());
            const Planet& p = sol.planets[size_t(m.parentPlanetIndex)];
            const double parentR = p.radiusKm * 1000.0;
            CHECK(m.orbitRadiusM >= 4.5 * parentR - 1.0);
            CHECK(m.orbitRadiusM <= 16.0 * parentR + 1.0);
            if (p.rings.present()) {
                CHECK(m.orbitRadiusM > p.rings.outerRadii * parentR * 1.2);
            }
            CHECK(m.radiusM >= 0.12 * parentR - 1.0 && m.radiusM <= 0.30 * parentR + 1.0);
            CHECK(m.orbitPeriodSec >= 1800.0 && m.orbitPeriodSec <= 9600.0);
            CHECK(m.inclinationRad >= -0.18 && m.inclinationRad <= 0.18);
        }
        CHECK(names.count("Luna") == 1);
        CHECK(names.count("Io") == 1);
        CHECK(names.count("Europa") == 1);
        CHECK(names.count("Ganymede") == 1);
        CHECK(names.count("Enceladus") == 1);
        CHECK(names.count("Titan") == 1);
    }

    // 2. Procedural systems: determinism, valid ranges, non-overlapping orbits on gas giants.
    {
        const Galaxy galaxy(1337);
        int gasGiantsChecked = 0;
        int totalProceduralMoons = 0;
        for (int x = 0; x < 8; ++x) {
            const CellKey key{1, 300 + x, 0, 5};
            const std::vector<Star> cell = galaxy.generateCell(key);
            for (uint32_t i = 0; i < cell.size() && i < 4; ++i) {
                const StarSystem sys = generateSystem(galaxy, {key, i}, cell[i]);
                const std::vector<MoonBody> a = generateSystemMoons(sys);
                const std::vector<MoonBody> b = generateSystemMoons(sys);
                CHECK(a.size() == b.size());
                for (size_t k = 0; k < a.size() && k < b.size(); ++k) CHECK(sameMoon(a[k], b[k]));
                totalProceduralMoons += int(a.size());

                for (const Planet& p : sys.planets) {
                    std::vector<MoonBody> pMoons;
                    for (const MoonBody& m : a) {
                        if (m.parentPlanetIndex == p.index) pMoons.push_back(m);
                    }
                    if (p.type == PlanetType::GasGiant) {
                        ++gasGiantsChecked;
                        CHECK(pMoons.size() >= 1 && pMoons.size() <= 3);
                    }
                    const double parentR = p.radiusKm * 1000.0;
                    for (size_t k = 0; k < pMoons.size(); ++k) {
                        const MoonBody& m = pMoons[k];
                        CHECK(!m.name.empty());
                        CHECK(m.orbitRadiusM >= 4.5 * parentR - 1.0);
                        CHECK(m.orbitRadiusM <= 16.0 * parentR + 1.0);
                        if (p.rings.present()) {
                            CHECK(m.orbitRadiusM > p.rings.outerRadii * parentR);
                        }
                        CHECK(m.radiusM >= 0.12 * parentR - 1.0 && m.radiusM <= 0.30 * parentR + 1.0);
                        CHECK(m.orbitPeriodSec >= 1800.0 && m.orbitPeriodSec <= 9600.0);
                        CHECK(m.inclinationRad >= -0.18 && m.inclinationRad <= 0.18);
                        if (k > 0) {
                            // Strictly increasing, non-overlapping orbits (including moon radii).
                            const MoonBody& prev = pMoons[k - 1];
                            CHECK(m.orbitRadiusM - m.radiusM > prev.orbitRadiusM + prev.radiusM);
                        }
                    }
                }
            }
        }
        CHECK(gasGiantsChecked > 0);
        CHECK(totalProceduralMoons > 10);
    }

    // 3. evaluateMoonPositionM: radius conservation, periodic return, and orbital motion.
    {
        MoonBody moon;
        moon.name = "Test I";
        moon.parentPlanetIndex = 0;
        moon.orbitRadiusM = 5.0e7;
        moon.orbitPeriodSec = 3600.0;
        moon.inclinationRad = 0.14;
        moon.initialPhaseRad = 0.85;
        moon.radiusM = 1.5e6;
        moon.seed = 0x123456789abcdef0ull;

        const dvec3 parentPosM{1.5e11, -2.0e9, 4.0e10};
        for (double t : {0.0, 450.0, 1234.5, 3600.0, 1.0e8}) {
            const dvec3 pos = evaluateMoonPositionM(moon, parentPosM, t);
            const double r = length(pos - parentPosM);
            CHECK(std::fabs(r - moon.orbitRadiusM) < 1e-6 * moon.orbitRadiusM);

            const dvec3 posLater = evaluateMoonPositionM(moon, parentPosM, t + moon.orbitPeriodSec);
            CHECK(length(posLater - pos) < 1e-3);
        }
        const dvec3 p0 = evaluateMoonPositionM(moon, parentPosM, 0.0);
        const dvec3 pQuarter = evaluateMoonPositionM(moon, parentPosM, 0.25 * moon.orbitPeriodSec);
        // Quarter orbit separates by sqrt(2) * orbitRadiusM.
        CHECK(std::fabs(length(pQuarter - p0) - std::sqrt(2.0) * moon.orbitRadiusM) < 1e-5 * moon.orbitRadiusM);
    }

    // 4. evaluatePlanetOrbitalOffsetM: zero at t=0, conserves heliocentric radius, periodic.
    {
        Planet p;
        p.posKm = {kAuKm, 0.02 * kAuKm, 0.5 * kAuKm};
        p.periodDays = 365.25;
        const dvec3 off0 = evaluatePlanetOrbitalOffsetM(p, 0.0);
        CHECK(length(off0) == 0.0);

        const double baseR = length(p.posKm * 1000.0);
        const dvec3 offMid = evaluatePlanetOrbitalOffsetM(p, 100.0 * 86400.0);
        CHECK(length(offMid) > 1.0e9);
        CHECK(std::fabs(length(p.posKm * 1000.0 + offMid) - baseR) < 1e-6 * baseR);

        const dvec3 offFull = evaluatePlanetOrbitalOffsetM(p, p.periodDays * 86400.0);
        CHECK(length(offFull) < 1e-2);
    }

    // 5. evaluateSolarEclipse: unaligned, behind, farther than star, totality, smooth partial overlap.
    {
        const dvec3 starPosM{0.0, 0.0, 0.0};
        const double starR = 7.0e8;      // ~1 solar radius
        const dvec3 obsPosM{1.5e11, 0.0, 0.0};  // 1 AU away -> star angular radius ~0.00467 rad

        // Unaligned (perpendicular to star).
        CHECK(evaluateSolarEclipse(obsPosM, starPosM, starR, {1.5e11, 4.0e8, 0.0}, 2.0e6) == 0.0f);

        // Behind observer (farther from star than observer is).
        CHECK(evaluateSolarEclipse(obsPosM, starPosM, starR, {1.504e11, 0.0, 0.0}, 2.0e6) == 0.0f);

        // Farther than star (on the opposite side of the star).
        CHECK(evaluateSolarEclipse(obsPosM, starPosM, starR, {-1.0e10, 0.0, 0.0}, 2.0e8) == 0.0f);

        // Direct collinear totality: occluder at 3.8e8 m from observer with radius 2.2e6 m (rO ~0.00579 > rS ~0.00467).
        const dvec3 occTotal{1.5e11 - 3.8e8, 0.0, 0.0};
        const float tot = evaluateSolarEclipse(obsPosM, starPosM, starR, occTotal, 2.2e6);
        CHECK(tot > 0.9f && tot <= 1.0f);

        // Smooth partial overlap: sweep lateral offset from 0 to outside contact.
        float prev = 1.0f;
        int partialSteps = 0;
        for (int s = 1; s <= 20; ++s) {
            const double lat = double(s) * 2.5e5;  // up to 5.0e6 m lateral offset
            const dvec3 occPart{1.5e11 - 3.8e8, lat, 0.0};
            const float f = evaluateSolarEclipse(obsPosM, starPosM, starR, occPart, 2.2e6);
            CHECK(f >= 0.0f && f <= prev + 1e-6f);
            if (f > 0.05f && f < 0.95f) ++partialSteps;
            prev = f;
        }
        CHECK(partialSteps >= 5);
        CHECK(prev == 0.0f);
    }

    // 6. evaluateSystemSolarEclipse: placing observer directly in Luna's umbra yields totality.
    {
        const Universe u(0);
        const Galaxy mw(u.home().params);
        const std::vector<Star> solCell = mw.generateCell(kSolStarId.cell);
        const StarSystem sol = generateSystem(mw, kSolStarId, solCell[kSolStarId.index]);
        const std::vector<MoonBody> moons = generateSystemMoons(sol);

        const MoonBody* luna = nullptr;
        for (const MoonBody& m : moons) {
            if (m.name == "Luna") luna = &m;
        }
        CHECK(luna != nullptr);
        if (luna) {
            const Planet& earth = sol.planets[size_t(luna->parentPlanetIndex)];
            const double t = 1234.0;
            const dvec3 lunaPosM = evaluateMoonPositionM(*luna, earth.posKm * 1000.0, t);
            const dvec3 awayFromStar = normalize(lunaPosM);
            // Place observer just behind Luna along the star->Luna ray.
            const dvec3 shadowObsM = lunaPosM + awayFromStar * (luna->radiusM * 4.0);
            const float ec = evaluateSystemSolarEclipse(sol, moons, shadowObsM, t, earth.index);
            CHECK(ec > 0.9f);
        }
    }

    if (failures == 0) {
        std::printf("PASS test_orbits\n");
        return 0;
    }
    std::printf("FAIL test_orbits (%d failures)\n", failures);
    return 1;
}
