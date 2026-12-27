#include "galaxy/orbits.h"

#include <algorithm>
#include <cmath>

#include "core/hash.h"

namespace wx {

namespace {

constexpr double kSolarRadiusM = 695700.0e3;  // solar radius in metres

const char* romanNumeral(int n) {
    switch (n) {
        case 1: return "I";
        case 2: return "II";
        case 3: return "III";
        case 4: return "IV";
        default: return "V";
    }
}

std::array<float, 3> pickMoonAlbedo(Rng& rng, PlanetType parentType, int slot) {
    // Palette: rocky grey, icy blue-white, volcanic sulfur-ochre, dusty rust.
    std::array<float, 3> base{0.58f, 0.57f, 0.55f};
    const double u = rng.uniform();
    if (parentType == PlanetType::Ice || parentType == PlanetType::IceGiant) {
        base = (u < 0.70) ? std::array<float, 3>{0.78f, 0.85f, 0.92f}
                          : std::array<float, 3>{0.62f, 0.64f, 0.68f};
    } else if (parentType == PlanetType::GasGiant) {
        if (slot == 0 && u < 0.45) {
            base = {0.85f, 0.72f, 0.35f};  // tidally heated volcanic sulfur-ochre
        } else if (u < 0.65) {
            base = {0.77f, 0.83f, 0.90f};  // icy blue-white
        } else if (u < 0.85) {
            base = {0.60f, 0.59f, 0.56f};  // rocky grey
        } else {
            base = {0.76f, 0.54f, 0.38f};  // dusty rust / amber
        }
    } else if (parentType == PlanetType::Desert || parentType == PlanetType::Lava) {
        base = (u < 0.55) ? std::array<float, 3>{0.72f, 0.50f, 0.39f}
                          : std::array<float, 3>{0.55f, 0.53f, 0.51f};
    } else {
        base = (u < 0.65) ? std::array<float, 3>{0.61f, 0.60f, 0.58f}
               : (u < 0.85) ? std::array<float, 3>{0.75f, 0.81f, 0.88f}
                            : std::array<float, 3>{0.71f, 0.54f, 0.44f};
    }
    for (float& c : base) {
        c = float(clampd(double(c) + rng.range(-0.05, 0.05), 0.25, 0.95));
    }
    return base;
}

double ascendingNodeRad(uint64_t seed) {
    Rng rng(hashCombine(seed, 0x4E4F4445ull));
    return rng.range(0.0, 2.0 * kPi);
}

MoonBody makeCuratedMoon(const Planet& parent, const char* name, double orbitRadii,
                         double periodSec, double inclinationRad, double radiusRatio,
                         std::array<float, 3> albedo, uint64_t tag) {
    const double parentR = parent.radiusKm * 1000.0;
    const uint64_t seed = hashCombine(parent.seed, 0x4D4F4F4Eull, tag);
    Rng rng(seed);
    MoonBody m;
    m.name = name;
    m.parentPlanetIndex = parent.index;
    m.orbitRadiusM = orbitRadii * parentR;
    m.orbitPeriodSec = periodSec;
    m.inclinationRad = inclinationRad;
    m.initialPhaseRad = rng.range(0.0, 2.0 * kPi);
    m.radiusM = radiusRatio * parentR;
    m.albedoRgb = albedo;
    m.seed = seed;
    return m;
}

}  // namespace

std::vector<MoonBody> generateSystemMoons(const StarSystem& sys) {
    std::vector<MoonBody> moons;
    if (sys.planets.empty()) return moons;

    if (sys.name == "Sol") {
        for (const Planet& p : sys.planets) {
            if (p.name == "Earth") {
                moons.push_back(makeCuratedMoon(p, "Luna", 6.2, 4200.0, 0.089, 0.27,
                                                {0.62f, 0.61f, 0.59f}, 1));
            } else if (p.name == "Jupiter") {
                moons.push_back(makeCuratedMoon(p, "Io", 5.2, 2100.0, 0.015, 0.14,
                                                {0.86f, 0.74f, 0.36f}, 1));
                moons.push_back(makeCuratedMoon(p, "Europa", 7.8, 3900.0, -0.032, 0.13,
                                                {0.76f, 0.82f, 0.88f}, 2));
                moons.push_back(makeCuratedMoon(p, "Ganymede", 11.4, 6800.0, 0.048, 0.18,
                                                {0.60f, 0.58f, 0.54f}, 3));
            } else if (p.name == "Saturn") {
                moons.push_back(makeCuratedMoon(p, "Enceladus", 5.4, 2600.0, -0.025, 0.125,
                                                {0.86f, 0.91f, 0.96f}, 1));
                moons.push_back(makeCuratedMoon(p, "Titan", 10.6, 7400.0, 0.062, 0.19,
                                                {0.82f, 0.64f, 0.38f}, 2));
            }
        }
        return moons;
    }

    for (const Planet& p : sys.planets) {
        if (p.radiusKm <= 0.0) continue;
        Rng rng(hashCombine(p.seed, 0x4D4F4F4Eull));

        int count = 0;
        if (p.type == PlanetType::GasGiant) {
            count = rng.rangeInt(1, 3);
        } else if (p.type == PlanetType::IceGiant) {
            count = rng.rangeInt(1, 3);
        } else if (p.type == PlanetType::Terran || p.type == PlanetType::Ocean || p.type == PlanetType::Ice) {
            if (p.radiusKm >= 4000.0 && (p.moons > 0 || rng.uniform() < 0.55)) {
                count = 1;
            }
        }
        if (count <= 0) continue;

        const double parentR = p.radiusKm * 1000.0;
        const double minOrbitMult = std::max(4.5, p.rings.present() ? p.rings.outerRadii + 1.8 : 4.5);
        const double maxOrbitMult = 16.0;
        const double span = std::max(maxOrbitMult - minOrbitMult, 1.0);

        // Allocate non-overlapping radial bands from inner to outer.
        double prevMult = minOrbitMult - 1.2;
        for (int i = 0; i < count; ++i) {
            const double bandLo = minOrbitMult + (span * double(i)) / double(count);
            const double bandHi = minOrbitMult + (span * double(i + 1)) / double(count);
            const double safeLo = std::max(bandLo, prevMult + 1.8);
            const double mult = (safeLo < bandHi) ? rng.range(safeLo, bandHi) : std::min(maxOrbitMult, safeLo);
            prevMult = mult;

            const double radiusRatio = rng.range(0.12, 0.30);
            // Keplerian-ordered period in [1800, 9600] game seconds so inner moons visibly overtake outer ones.
            const double normA = clampd((mult - 4.5) / (16.0 - 4.5), 0.0, 1.0);
            const double keplerT = 1800.0 + (9600.0 - 1800.0) * std::pow(normA, 1.5);
            const double periodSec = clampd(keplerT * rng.range(0.92, 1.08), 1800.0, 9600.0);

            MoonBody m;
            m.name = p.name + " " + romanNumeral(i + 1);
            m.parentPlanetIndex = p.index;
            m.orbitRadiusM = mult * parentR;
            m.orbitPeriodSec = periodSec;
            m.inclinationRad = rng.range(-0.18, 0.18);
            m.initialPhaseRad = rng.range(0.0, 2.0 * kPi);
            m.radiusM = radiusRatio * parentR;
            m.albedoRgb = pickMoonAlbedo(rng, p.type, i);
            m.seed = hashCombine(p.seed, 0x4D4F4F4Eull, uint64_t(i + 1));
            moons.push_back(std::move(m));
        }
    }

    return moons;
}

dvec3 evaluateMoonPositionM(const MoonBody& moon, const dvec3& parentPosM, double worldClockSec) {
    if (!(moon.orbitRadiusM > 0.0)) return parentPosM;
    double phase = moon.initialPhaseRad;
    if (moon.orbitPeriodSec > 0.0 && std::isfinite(moon.orbitPeriodSec)) {
        const double wrapped = std::fmod(worldClockSec, moon.orbitPeriodSec);
        phase += 2.0 * kPi * (wrapped / moon.orbitPeriodSec);
    }

    const double c = std::cos(phase);
    const double s = std::sin(phase);
    const double ci = std::cos(moon.inclinationRad);
    const double si = std::sin(moon.inclinationRad);

    // Point on inclined circle of exact radius orbitRadiusM.
    const double lx = moon.orbitRadiusM * c;
    const double ly = moon.orbitRadiusM * s * si;
    const double lz = moon.orbitRadiusM * s * ci;

    // Rotate orbital plane around Y by the moon's deterministic ascending node.
    const double node = ascendingNodeRad(moon.seed);
    const double cn = std::cos(node);
    const double sn = std::sin(node);
    const dvec3 offset{lx * cn - lz * sn, ly, lx * sn + lz * cn};
    return parentPosM + offset;
}

dvec3 evaluateMoonPositionKm(const MoonBody& moon, const Planet& parent, double worldClockSec) {
    return evaluateMoonPositionM(moon, parent.posKm * 1000.0, worldClockSec) * 0.001;
}

dvec3 evaluatePlanetOrbitalOffsetM(const Planet& planet, double worldClockSec) {
    const double periodSec = planet.periodDays * 86400.0;
    if (!(periodSec > 0.0) || !std::isfinite(periodSec) || worldClockSec == 0.0) {
        return dvec3{0.0, 0.0, 0.0};
    }
    const double wrapped = std::fmod(worldClockSec, periodSec);
    const double dTheta = 2.0 * kPi * (wrapped / periodSec);
    const double c = std::cos(dTheta);
    const double s = std::sin(dTheta);
    const dvec3 baseM = planet.posKm * 1000.0;
    const dvec3 rotatedM{baseM.x * c - baseM.z * s, baseM.y, baseM.x * s + baseM.z * c};
    return rotatedM - baseM;
}

float evaluateSolarEclipse(const dvec3& observerPosM, const dvec3& starPosM, double starRadiusM,
                           const dvec3& occluderPosM, double occluderRadiusM) {
    if (!(starRadiusM > 0.0) || !(occluderRadiusM > 0.0)) return 0.0f;

    const dvec3 toStar = starPosM - observerPosM;
    const dvec3 toOcc = occluderPosM - observerPosM;
    const double dStar = length(toStar);
    const double dOcc = length(toOcc);
    if (dStar <= 1e-6 || dOcc <= 1e-6) return 0.0f;
    if (dOcc >= dStar) return 0.0f;

    const dvec3 dirStar = toStar / dStar;
    const dvec3 dirOcc = toOcc / dOcc;
    const double cosSep = dot(dirStar, dirOcc);
    if (cosSep <= 0.0) return 0.0f;

    const double rS = std::asin(clampd(starRadiusM / dStar, 0.0, 1.0));
    const double rO = std::asin(clampd(occluderRadiusM / dOcc, 0.0, 1.0));
    if (rS <= 1e-12) return 0.0f;

    const double sep = std::acos(clampd(cosSep, -1.0, 1.0));
    if (sep >= rS + rO) return 0.0f;
    if (sep + rS <= rO) return 1.0f;
    if (sep + rO <= rS) {
        return float(clampd((rO * rO) / (rS * rS), 0.0, 1.0));
    }

    const double cosA = clampd((sep * sep + rS * rS - rO * rO) / (2.0 * sep * rS), -1.0, 1.0);
    const double cosB = clampd((sep * sep + rO * rO - rS * rS) / (2.0 * sep * rO), -1.0, 1.0);
    const double a = std::acos(cosA);
    const double b = std::acos(cosB);
    const double tri = std::sqrt(std::max(0.0, (-sep + rS + rO) * (sep + rS - rO) * (sep - rS + rO) * (sep + rS + rO)));
    const double overlapArea = rS * rS * a + rO * rO * b - 0.5 * tri;
    const double starArea = kPi * rS * rS;
    return float(clampd(overlapArea / starArea, 0.0, 1.0));
}

float evaluateSystemSolarEclipse(const StarSystem& sys, const std::vector<MoonBody>& moons,
                                 const dvec3& observerPosM, double worldClockSec,
                                 int excludePlanetIndex) {
    if (sys.star.cls == StarClass::BlackHole) return 0.0f;
    const dvec3 starPosM{0.0, 0.0, 0.0};
    const double starRadiusM = sys.star.radius * kSolarRadiusM;
    if (!(starRadiusM > 0.0)) return 0.0f;

    float best = 0.0f;
    for (const MoonBody& moon : moons) {
        if (moon.parentPlanetIndex < 0 || size_t(moon.parentPlanetIndex) >= sys.planets.size()) continue;
        const Planet& parent = sys.planets[size_t(moon.parentPlanetIndex)];
        const dvec3 moonPosM = evaluateMoonPositionM(moon, parent.posKm * 1000.0, worldClockSec);
        best = std::max(best, evaluateSolarEclipse(observerPosM, starPosM, starRadiusM, moonPosM, moon.radiusM));
    }
    for (const Planet& p : sys.planets) {
        if (p.index == excludePlanetIndex) continue;
        best = std::max(best, evaluateSolarEclipse(observerPosM, starPosM, starRadiusM, p.posKm * 1000.0, p.radiusKm * 1000.0));
    }
    return best;
}

}  // namespace wx
