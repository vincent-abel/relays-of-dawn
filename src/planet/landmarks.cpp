#include "planet/landmarks.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "core/hash.h"

namespace wx {

namespace {

// Cell size for deterministic 3D surface grid hashing (metres). Larger than max landmark radius (420 m)
// so a 3x3x3 cell neighborhood around any surface point is guaranteed to cover every overlapping landmark.
constexpr double kLandmarkCellM = 550.0;
constexpr double kLandmarkSpawnChance = 0.44;
constexpr uint64_t kLandmarkSalt = 0x4C4E444D4B53ull;
constexpr uint64_t kLandmarkIdSalt = 0x535552464C4Dull;

struct BiomeKinds {
    std::array<LandmarkKind, 4> kinds{};
    int count = 0;
};

BiomeKinds biomeLandmarkKinds(PlanetType type) {
    BiomeKinds out;
    switch (type) {
        case PlanetType::Barren:
            // Rocky / Barren worlds: Canyons & Impact Craters.
            out.kinds = {LandmarkKind::Canyon, LandmarkKind::ImpactCrater, LandmarkKind::Canyon, LandmarkKind::Canyon};
            out.count = 2;
            break;
        case PlanetType::Desert:
            // Desert worlds: Canyons & Crystal Caverns.
            out.kinds = {LandmarkKind::Canyon, LandmarkKind::CrystalCavern, LandmarkKind::Canyon, LandmarkKind::Canyon};
            out.count = 2;
            break;
        case PlanetType::Ice:
            // Ice worlds: Impact Craters, Thermal Geysers & Crystal Caverns.
            out.kinds = {LandmarkKind::ImpactCrater, LandmarkKind::ThermalGeyser, LandmarkKind::CrystalCavern, LandmarkKind::Canyon};
            out.count = 3;
            break;
        case PlanetType::Lava:
            // Volcanic worlds: Thermal Geysers & Crystal Caverns.
            out.kinds = {LandmarkKind::ThermalGeyser, LandmarkKind::CrystalCavern, LandmarkKind::Canyon, LandmarkKind::Canyon};
            out.count = 2;
            break;
        case PlanetType::Terran:
        case PlanetType::Ocean:
            // Temperate / Lush worlds: Thermal Geysers & Crystal Caverns.
            out.kinds = {LandmarkKind::ThermalGeyser, LandmarkKind::CrystalCavern, LandmarkKind::Canyon, LandmarkKind::Canyon};
            out.count = 2;
            break;
        case PlanetType::GasGiant:
        case PlanetType::IceGiant:
            out.count = 0;
            break;
    }
    return out;
}

bool makeCellLandmark(uint64_t planetSeed, PlanetType type, double planetRadiusM,
                      int64_t i, int64_t j, int64_t k, SurfaceLandmark& out) {
    const BiomeKinds biome = biomeLandmarkKinds(type);
    if (biome.count <= 0 || planetRadiusM <= 0.0) return false;

    const uint64_t h = hashCombine(planetSeed, kLandmarkSalt, uint64_t(i), uint64_t(j), uint64_t(k));
    Rng rng(h);
    if (rng.uniform() >= kLandmarkSpawnChance) return false;

    const dvec3 inCell((double(i) + rng.uniform()) * kLandmarkCellM,
                       (double(j) + rng.uniform()) * kLandmarkCellM,
                       (double(k) + rng.uniform()) * kLandmarkCellM);
    const double len = length(inCell);
    if (len < 1e-6) return false;
    const dvec3 dir = inCell / len;

    // Ownership test: ensure each landmark belongs uniquely to the grid cell containing its sphere projection.
    const dvec3 onSphere = dir * planetRadiusM;
    if (int64_t(std::floor(onSphere.x / kLandmarkCellM)) != i ||
        int64_t(std::floor(onSphere.y / kLandmarkCellM)) != j ||
        int64_t(std::floor(onSphere.z / kLandmarkCellM)) != k) {
        return false;
    }

    uint64_t id = hashCombine(planetSeed, kLandmarkIdSalt, uint64_t(i), uint64_t(j), uint64_t(k));
    if (id == 0) id = 1;

    const int pick = std::clamp(int(rng.uniform() * double(biome.count)), 0, biome.count - 1);
    const LandmarkKind kind = biome.kinds[size_t(pick)];

    out.id = id;
    out.kind = kind;
    out.unitDir = dir;
    switch (kind) {
        case LandmarkKind::Canyon:
            out.radiusM = rng.range(140.0, 420.0);
            out.depthOrHeightM = rng.range(18.0, 48.0);
            out.cyclePeriodSec = 0.0;
            break;
        case LandmarkKind::ImpactCrater:
            out.radiusM = rng.range(140.0, 420.0);
            out.depthOrHeightM = rng.range(16.0, 44.0);
            out.cyclePeriodSec = 0.0;
            break;
        case LandmarkKind::ThermalGeyser:
            out.radiusM = rng.range(18.0, 45.0);
            out.depthOrHeightM = rng.range(16.0, 34.0);
            out.cyclePeriodSec = rng.range(14.0, 28.0);
            break;
        case LandmarkKind::CrystalCavern:
            out.radiusM = rng.range(18.0, 45.0);
            out.depthOrHeightM = rng.range(6.0, 15.0);
            out.cyclePeriodSec = 0.0;
            break;
    }
    return true;
}

double surfaceArcDistanceM(const dvec3& a, const dvec3& b, double planetRadiusM) {
    const double d = clampd(dot(a, b), -1.0, 1.0);
    return std::acos(d) * planetRadiusM;
}

void localTangentAxes(const dvec3& up, dvec3& east, dvec3& north) {
    east = normalize(cross(std::fabs(up.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0), up));
    north = cross(up, east);
}

}  // namespace

std::vector<SurfaceLandmark> generatePlanetLandmarks(uint64_t planetSeed, PlanetType type, double planetRadiusM,
                                                     const dvec3& focusDir, double searchRadiusM) {
    std::vector<SurfaceLandmark> result;
    if (!isLandable(type) || planetRadiusM <= 0.0 || searchRadiusM <= 0.0) return result;
    const double focusLen = length(focusDir);
    if (focusLen < 1e-12) return result;

    const dvec3 fDir = focusDir / focusLen;
    const dvec3 focusPos = fDir * planetRadiusM;

    const int64_t ci = int64_t(std::floor(focusPos.x / kLandmarkCellM));
    const int64_t cj = int64_t(std::floor(focusPos.y / kLandmarkCellM));
    const int64_t ck = int64_t(std::floor(focusPos.z / kLandmarkCellM));
    const int64_t span = int64_t(std::ceil((searchRadiusM + kLandmarkCellM) / kLandmarkCellM));

    struct ScoredLandmark {
        SurfaceLandmark lm;
        double distM;
    };
    std::vector<ScoredLandmark> scored;

    for (int64_t i = ci - span; i <= ci + span; ++i) {
        for (int64_t j = cj - span; j <= cj + span; ++j) {
            for (int64_t k = ck - span; k <= ck + span; ++k) {
                const dvec3 middle((double(i) + 0.5) * kLandmarkCellM,
                                   (double(j) + 0.5) * kLandmarkCellM,
                                   (double(k) + 0.5) * kLandmarkCellM);
                if (std::fabs(length(middle) - planetRadiusM) > kLandmarkCellM * 0.9) continue;
                if (length(middle - focusPos) > searchRadiusM + kLandmarkCellM * 1.5) continue;

                SurfaceLandmark lm;
                if (!makeCellLandmark(planetSeed, type, planetRadiusM, i, j, k, lm)) continue;
                const double distM = surfaceArcDistanceM(lm.unitDir, fDir, planetRadiusM);
                if (distM <= searchRadiusM) {
                    scored.push_back({lm, distM});
                }
            }
        }
    }

    std::sort(scored.begin(), scored.end(), [](const ScoredLandmark& a, const ScoredLandmark& b) {
        if (std::fabs(a.distM - b.distM) > 1e-6) return a.distM < b.distM;
        return a.lm.id < b.lm.id;
    });

    result.reserve(scored.size());
    for (const ScoredLandmark& s : scored) result.push_back(s.lm);
    return result;
}

double evaluateLandmarkHeightDelta(const SurfaceLandmark& lm, double distM, double alongAngleRad) {
    if (lm.radiusM <= 0.0 || lm.depthOrHeightM <= 0.0) return 0.0;
    const double d = std::max(0.0, distM);
    if (d >= lm.radiusM) return 0.0;

    const double u = d / lm.radiusM;  // strictly in [0, 1)
    const double depth = lm.depthOrHeightM;

    switch (lm.kind) {
        case LandmarkKind::ImpactCrater: {
            // Bowled inner basin transitioning smoothly to a raised ejecta rim, decaying to exact 0 at u = 1.
            const double bowlT = 1.0 - smoothstep(0.0, 0.76, u);
            const double bowl = -depth * std::pow(bowlT, 1.35);
            const double rimEnv = smoothstep(0.54, 0.80, u) * (1.0 - smoothstep(0.80, 1.0, u));
            const double rimVar = 1.0 + 0.10 * std::sin(alongAngleRad * 3.0 + double(lm.id % 97));
            const double rim = 0.28 * depth * rimEnv * rimVar;
            return bowl + rim;
        }
        case LandmarkKind::Canyon: {
            // Winding gorge depression with raised rim walls along the canyon axis, tapering smoothly to 0 at u = 1.
            const double orient = double(lm.id % 3600) * (kPi / 1800.0);
            const double relAngle = alongAngleRad - orient;
            const double along = u * std::cos(relAngle);
            const double across = u * std::sin(relAngle);
            const double meander = 0.14 * std::sin(along * kPi * 1.5);
            const double w = std::fabs(across - meander);
            const double outerFade = 1.0 - smoothstep(0.66, 1.0, u);
            const double gorge = -depth * (1.0 - smoothstep(0.10, 0.42, w));
            const double rim = 0.24 * depth * smoothstep(0.28, 0.48, w) * (1.0 - smoothstep(0.48, 0.74, w));
            return (gorge + rim) * outerFade;
        }
        case LandmarkKind::ThermalGeyser: {
            // Subtle geothermal sinter cone with a narrow central vent.
            const double scale = std::min(depth, 14.0);
            const double vent = -0.14 * scale * (1.0 - smoothstep(0.0, 0.24, u));
            const double mound = 0.18 * scale * smoothstep(0.14, 0.42, u) * (1.0 - smoothstep(0.48, 1.0, u));
            return vent + mound;
        }
        case LandmarkKind::CrystalCavern: {
            // Sunken crystalline hollow with a gentle mineral lip.
            const double hollow = -0.28 * depth * (1.0 - smoothstep(0.0, 0.72, u));
            const double lip = 0.10 * depth * smoothstep(0.55, 0.78, u) * (1.0 - smoothstep(0.78, 1.0, u));
            return hollow + lip;
        }
    }
    return 0.0;
}

float evaluateGeyserEruption(const SurfaceLandmark& lm, double worldClockSec) {
    if (lm.kind != LandmarkKind::ThermalGeyser || lm.cyclePeriodSec <= 0.0) return 0.0f;
    const double phaseOffset = double(lm.id % 10000) / 10000.0;
    double phase = std::fmod(worldClockSec / lm.cyclePeriodSec + phaseOffset, 1.0);
    if (phase < 0.0) phase += 1.0;

    // Dormant for the first 52% of the cycle, sharp eruption surge 52%..64%, active sustained jet 64%..86%,
    // smooth steam dissipation 86%..100%.
    if (phase < 0.52) return 0.0f;
    const double rise = smoothstep(0.52, 0.64, phase);
    const double fall = 1.0 - smoothstep(0.84, 1.0, phase);
    const double pulse = 0.88 + 0.12 * std::sin((phase - 0.52) * kPi * 12.0);
    const double val = clampd(rise * fall * pulse, 0.0, 1.0);
    return float(val);
}

double evaluateLandmarkFieldKm(uint64_t planetSeed, PlanetType type, double planetRadiusM, const dvec3& dir) {
    if (!isLandable(type) || planetRadiusM <= 0.0) return 0.0;
    const dvec3 posM = dir * planetRadiusM;
    const int64_t ci = int64_t(std::floor(posM.x / kLandmarkCellM));
    const int64_t cj = int64_t(std::floor(posM.y / kLandmarkCellM));
    const int64_t ck = int64_t(std::floor(posM.z / kLandmarkCellM));

    double totalDeltaM = 0.0;
    for (int64_t i = ci - 1; i <= ci + 1; ++i) {
        for (int64_t j = cj - 1; j <= cj + 1; ++j) {
            for (int64_t k = ck - 1; k <= ck + 1; ++k) {
                const dvec3 middle((double(i) + 0.5) * kLandmarkCellM,
                                   (double(j) + 0.5) * kLandmarkCellM,
                                   (double(k) + 0.5) * kLandmarkCellM);
                if (std::fabs(length(middle) - planetRadiusM) > kLandmarkCellM * 0.9) continue;

                SurfaceLandmark lm;
                if (!makeCellLandmark(planetSeed, type, planetRadiusM, i, j, k, lm)) continue;

                const dvec3 diffM = (dir - lm.unitDir) * planetRadiusM;
                const double distM = length(diffM);
                if (distM >= lm.radiusM) continue;

                dvec3 east, north;
                localTangentAxes(lm.unitDir, east, north);
                const double angle = std::atan2(dot(diffM, north), dot(diffM, east));
                totalDeltaM += evaluateLandmarkHeightDelta(lm, distM, angle);
            }
        }
    }
    return totalDeltaM / 1000.0;
}

bool inCrystalCavern(uint64_t planetSeed, PlanetType type, double planetRadiusM, const dvec3& dir) {
    const dvec3 at = normalize(dir);
    for (const SurfaceLandmark& lm : generatePlanetLandmarks(planetSeed, type, planetRadiusM, at, 60.0)) {
        if (lm.kind != LandmarkKind::CrystalCavern) continue;
        if (std::acos(clampd(dot(lm.unitDir, at), -1.0, 1.0)) * planetRadiusM <= lm.radiusM) return true;
    }
    return false;
}

}  // namespace wx
