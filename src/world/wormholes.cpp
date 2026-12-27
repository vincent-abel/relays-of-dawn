#include "world/wormholes.h"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <vector>

#include "core/hash.h"
#include "galaxy/real_stars.h"
#include "galaxy/spin.h"
#include "galaxy/system.h"
#include "planet/civilization.h"
#include "planet/terrain.h"

namespace wx {

namespace {

constexpr int kBlockSize = 4;
constexpr int kCityBlockXZ = 6;
constexpr int kCityBlockY = 3;
constexpr char kCrockfordAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

auto starOrderKey(const StarId& id) {
    return std::make_tuple(id.cell.level, id.cell.x, id.cell.y, id.cell.z, id.index);
}

uint64_t canonicalPairId(uint64_t seed, const StarId& a, const StarId& b, uint64_t tag) {
    const bool aFirst = starOrderKey(a) <= starOrderKey(b);
    const StarId& first = aFirst ? a : b;
    const StarId& second = aFirst ? b : a;
    uint64_t h = hashCombine(seed, tag,
                             uint64_t(first.cell.level), uint64_t(first.cell.x),
                             uint64_t(first.cell.y), uint64_t(first.cell.z), uint64_t(first.index));
    h = hashCombine(h,
                    uint64_t(second.cell.level), uint64_t(second.cell.x),
                    uint64_t(second.cell.y), uint64_t(second.cell.z), uint64_t(second.index));
    return h == 0 ? 1ull : h;
}

bool isCrockfordChar(char c) {
    for (int i = 0; i < 32; ++i) {
        if (kCrockfordAlphabet[i] == c) return true;
    }
    return false;
}

dvec3 spaceWormholeLocalPosM(uint64_t universeSeed, const StarId& id) {
    Rng rng(hashCombine(universeSeed, CellKeyHash{}(id.cell), uint64_t(id.index), 0x53505748504F5349ull));
    const double orbitAu = rng.range(2.2, 5.5);
    const double phase = rng.range(0.0, 2.0 * kPi);
    const double incl = (rng.uniform() < 0.5 ? 1.0 : -1.0) * rng.range(0.28, 0.65);
    const double rM = orbitAu * kAuKm * 1000.0;
    return {
        rM * std::cos(phase) * std::cos(incl),
        rM * std::sin(incl),
        rM * std::sin(phase) * std::cos(incl),
    };
}

bool findSpaceWormholePartner(uint64_t universeSeed, const StarId& srcId, const dvec3& originLy,
                              const Galaxy& galaxy, StarId& outDestId, dvec3& outDestPosLy) {
    Rng rng(hashCombine(universeSeed, CellKeyHash{}(srcId.cell), uint64_t(srcId.index), 0x5350574844455354ull));
    const dvec3 toCenter = (length(originLy) > 1.0) ? normalize(-originLy) : dvec3{1.0, 0.0, 0.0};

    for (int attempt = 0; attempt < 16; ++attempt) {
        dvec3 dir;
        if (attempt < 12) {
            const double az = rng.range(0.0, 2.0 * kPi);
            const double elev = rng.range(-0.22, 0.22);
            dir = {std::cos(az) * std::cos(elev), std::sin(elev), std::sin(az) * std::cos(elev)};
        } else {
            const double jitterAz = rng.range(-0.6, 0.6);
            const double c = std::cos(jitterAz);
            const double s = std::sin(jitterAz);
            dir = normalize(dvec3{
                toCenter.x * c - toCenter.z * s,
                rng.range(-0.12, 0.12),
                toCenter.x * s + toCenter.z * c,
            });
        }

        const double targetDistLy = rng.range(115.0, 405.0);
        const dvec3 targetLy = originLy + dir * targetDistLy;

        bool found = false;
        double bestErr = 1e30;
        StarId bestId;
        dvec3 bestPos;

        const int levels[2] = {1, 0};
        for (int li = 0; li < 2 && !found; ++li) {
            const int level = levels[li];
            const CellKey base = Galaxy::cellAt(level, targetLy);
            const int rad = (level == 1) ? 1 : 2;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dz = -rad; dz <= rad; ++dz) {
                    for (int dx = -rad; dx <= rad; ++dx) {
                        const CellKey cell{level, base.x + dx, base.y + dy, base.z + dz};
                        if (!galaxy.cellInsideGalaxy(cell)) continue;
                        const std::vector<Star> stars = galaxy.generateCell(cell);
                        for (uint32_t i = 0; i < stars.size(); ++i) {
                            const StarId candId{cell, i};
                            if (candId == srcId) continue;
                            if (galaxy.isCentralBlackHole(candId)) continue;
                            if (stars[i].cls == StarClass::BlackHole) continue;
                            const dvec3 pos = Galaxy::starPosition(cell, stars[i]);
                            const double dist = length(pos - originLy);
                            if (dist < kSpaceWormholeMinDestLy || dist > kSpaceWormholeMaxDestLy) continue;
                            const double err = length(pos - targetLy);
                            if (err < bestErr) {
                                bestErr = err;
                                bestId = candId;
                                bestPos = pos;
                                found = true;
                            }
                        }
                    }
                }
            }
        }

        if (found) {
            outDestId = bestId;
            outDestPosLy = bestPos;
            return true;
        }
    }
    return false;
}

int floorDiv(int a, int b) {
    return a >= 0 ? (a / b) : ((a - b + 1) / b);
}

struct BlockKey {
    int x = 0, y = 0, z = 0;
    bool operator==(const BlockKey& o) const { return x == o.x && y == o.y && z == o.z; }
};

BlockKey blockOf(const CellKey& c) {
    return {floorDiv(c.x, kBlockSize), floorDiv(c.y, kBlockSize), floorDiv(c.z, kBlockSize)};
}

// Fixed-point-free involution on block coordinates.
BlockKey pairBlock(const BlockKey& b) {
    return {b.x ^ 1, b.y ^ 2, b.z ^ 1};
}

BlockKey cityBlockOf(const CellKey& c) {
    return {floorDiv(c.x, kCityBlockXZ), floorDiv(c.y, kCityBlockY), floorDiv(c.z, kCityBlockXZ)};
}

// Fixed-point-free involution on city-wormhole blocks, keeping the same galactic latitude
// so paired advanced metropolises remain well inside the galactic disk.
BlockKey pairCityBlock(const BlockKey& b) {
    return {b.x ^ 2, b.y, b.z ^ 1};
}

CellKey blockWormholeCell(uint64_t galaxySeed, const BlockKey& b) {
    Rng rng(hashCombine(galaxySeed, uint64_t(b.x), uint64_t(b.y), uint64_t(b.z), 0x57484F4Cull));
    return CellKey{
        1,
        b.x * kBlockSize + rng.rangeInt(0, kBlockSize - 1),
        b.y * kBlockSize + rng.rangeInt(0, kBlockSize - 1),
        b.z * kBlockSize + rng.rangeInt(0, kBlockSize - 1),
    };
}

void wormholeLocalOrbit(uint64_t galaxySeed, const CellKey& cell, double& orbitAu, dvec3& posKm) {
    Rng rng(hashCombine(galaxySeed, CellKeyHash{}(cell), 0x5748504Full));
    orbitAu = rng.range(1.8, 4.5);
    const double phase = rng.range(0.0, 2.0 * kPi);
    const double incl = (rng.uniform() < 0.5 ? 1.0 : -1.0) * rng.range(0.25, 0.65);
    const double r = orbitAu * kAuKm;
    posKm = {
        r * std::cos(phase) * std::cos(incl),
        r * std::sin(incl),
        r * std::sin(phase) * std::cos(incl),
    };
}

bool validEndpoint(const Galaxy& galaxy, const CellKey& cell, StarId& outId, Star& outStar) {
    if (cell.level != 1 || !galaxy.cellInsideGalaxy(cell)) return false;
    const std::vector<Star> stars = galaxy.generateCell(cell);
    if (stars.empty()) return false;
    const StarId id{cell, 0};
    if (galaxy.isCentralBlackHole(id)) return false;
    const StarInfo info = galaxy.describe(id, stars[0]);
    if (info.cls == StarClass::BlackHole) return false;
    outId = id;
    outStar = stars[0];
    return true;
}

bool isEligibleCityHost(const Galaxy& galaxy, const StarId& id, const Planet& p) {
    if (!isLandable(p.type) || !p.city) return false;
    const bool isHub = galaxy.params().isMilkyWay && id == kSolStarId && p.index == 2;
    const CivilizationProfile prof = classifyPlanet(p, isHub);
    return prof.era == CivilizationEra::SciFi && prof.state == SettlementState::Metropolis;
}

const Planet* findEligiblePlanet(const Galaxy& galaxy, const StarId& id, const std::vector<Planet>& planets) {
    for (const Planet& p : planets) {
        if (isEligibleCityHost(galaxy, id, p)) return &p;
    }
    return nullptr;
}

bool findCanonicalCityHost(const Galaxy& galaxy, const BlockKey& blk, StarId& outId, Star& outStar, Planet& outPlanet) {
    // In the Milky Way, Earth/Sol is always the canonical hub of its block.
    if (galaxy.params().isMilkyWay && cityBlockOf(kSolStarId.cell) == blk) {
        StarId solId;
        Star solStar;
        if (validEndpoint(galaxy, kSolStarId.cell, solId, solStar) && !orbitalWormholeOf(galaxy, solId, solStar)) {
            const StarSystem sol = generateSystem(galaxy, solId, solStar, false);
            if (const Planet* earth = findEligiblePlanet(galaxy, solId, sol.planets)) {
                outId = solId;
                outStar = solStar;
                outPlanet = *earth;
                return true;
            }
        }
    }

    for (int dy = 0; dy < kCityBlockY; ++dy) {
        for (int dz = 0; dz < kCityBlockXZ; ++dz) {
            for (int dx = 0; dx < kCityBlockXZ; ++dx) {
                const CellKey cell{1, blk.x * kCityBlockXZ + dx, blk.y * kCityBlockY + dy, blk.z * kCityBlockXZ + dz};
                StarId candId;
                Star candStar;
                if (!validEndpoint(galaxy, cell, candId, candStar)) continue;
                if (orbitalWormholeOf(galaxy, candId, candStar)) continue;
                const StarSystem sys = generateSystem(galaxy, candId, candStar, false);
                if (const Planet* host = findEligiblePlanet(galaxy, candId, sys.planets)) {
                    outId = candId;
                    outStar = candStar;
                    outPlanet = *host;
                    return true;
                }
            }
        }
    }
    return false;
}

OrbitalWormhole buildCityWormhole(uint64_t galaxySeed, const StarId& hostId, const Planet& hostPlanet,
                                  const StarId& destId, const Star& destStar, const Planet& destPlanet) {
    OrbitalWormhole wh;
    wh.pairId = canonicalPairId(galaxySeed, hostId, destId, 0x434954595748ull);
    wh.code = formatWormholeCode(wh.pairId);
    wh.cityOrbital = true;
    wh.hostPlanet = hostPlanet.index;
    wh.destPlanet = destPlanet.index;
    wh.localOffsetKm = cityWormholeBodyOffsetKm(hostPlanet);
    wh.posKm = bodyToSystemKm(hostPlanet, 0.0, wh.localOffsetKm);
    wh.orbitAu = length(wh.posKm) / kAuKm;
    wh.radiusKm = std::max(hostPlanet.radiusKm * 0.22, 900.0);
    wh.captureRadiusKm = wh.radiusKm;
    wh.destStar = destId;
    wh.destStarPos = Galaxy::starPosition(destId.cell, destStar);
    wh.destPosKm = bodyToSystemKm(destPlanet, 0.0, cityWormholeBodyOffsetKm(destPlanet));
    wh.destName = (destPlanet.name == "Earth") ? "Earth (Sol)" : destPlanet.name;
    return wh;
}

}  // namespace

std::string formatWormholeCode(uint64_t pairId) {
    const uint64_t mixed = hashCombine(pairId, 0x5748434F4445ull);
    std::string out;
    out.reserve(12);
    out += "WH-";
    for (int i = 7; i >= 0; --i) {
        if (i == 3) out.push_back('-');
        out.push_back(kCrockfordAlphabet[(mixed >> (i * 5)) & 31ull]);
    }
    return out;
}

bool isValidWormholeCode(const std::string& code) {
    if (code.size() != 12) return false;
    if (code[0] != 'W' || code[1] != 'H' || code[2] != '-' || code[7] != '-') return false;
    for (size_t i = 3; i < 12; ++i) {
        if (i == 7) continue;
        if (!isCrockfordChar(code[i])) return false;
    }
    return true;
}

std::optional<SpaceWormhole> spaceWormholeInSystem(uint64_t universeSeed, const StarRecord& star,
                                                   const Galaxy& galaxy, const GalaxyCell& galaxyCell) {
    if (galaxy.isCentralBlackHole(star.id)) return std::nullopt;
    if (star.star.cls == StarClass::BlackHole) return std::nullopt;
    if (galaxy.describe(star.id, star.star).cls == StarClass::BlackHole) return std::nullopt;

    const bool guaranteedNearSol =
        galaxy.params().isMilkyWay && (star.id == kSolStarId || star.id == StarId{kSolCell, 1});
    const uint64_t spawnHash = hashCombine(
        universeSeed,
        uint64_t(star.id.cell.level),
        uint64_t(star.id.cell.x),
        uint64_t(star.id.cell.y),
        uint64_t(star.id.cell.z),
        uint64_t(star.id.index),
        0x5350574853504157ull);
    if (!guaranteedNearSol && (spawnHash % 1000ull) >= 100ull) return std::nullopt;

    const dvec3 originLy = (length(star.posLy) > 1e-6) ? star.posLy : Galaxy::starPosition(star.id.cell, star.star);
    StarId destId;
    dvec3 destPosLy;
    if (!findSpaceWormholePartner(universeSeed, star.id, originLy, galaxy, destId, destPosLy)) {
        return std::nullopt;
    }

    SpaceWormhole sw;
    sw.pairId = canonicalPairId(universeSeed, star.id, destId, 0x53504143455748ull);
    sw.code = formatWormholeCode(sw.pairId);
    sw.localPosM = spaceWormholeLocalPosM(universeSeed, star.id);
    sw.radiusM = kSpaceWormholeVisualRadiusM;
    sw.captureRadiusM = kSpaceWormholeCaptureRadiusM;
    sw.destSystemPosLy = destPosLy;
    sw.destStarId = destId;
    sw.destGalaxy = galaxyCell;
    sw.destName = galaxy.starName(destId);
    return sw;
}

OrbitalWormhole toOrbitalWormhole(const SpaceWormhole& sw) {
    OrbitalWormhole wh;
    wh.pairId = sw.pairId;
    wh.code = sw.code;
    wh.posKm = sw.localPosM / 1000.0;
    wh.radiusKm = sw.radiusM / 1000.0;
    wh.captureRadiusKm = sw.captureRadiusM / 1000.0;
    wh.orbitAu = length(wh.posKm) / kAuKm;
    wh.destStar = sw.destStarId;
    wh.destGalaxy = sw.destGalaxy;
    wh.destStarPos = sw.destSystemPosLy;
    wh.destPosKm = spaceWormholeLocalPosM(sw.pairId, sw.destStarId) / 1000.0;
    wh.destName = sw.destName;
    wh.spaceWormhole = true;
    return wh;
}

std::optional<OrbitalWormhole> orbitalWormholeOf(const Galaxy& galaxy, const StarId& id, const Star& star) {
    if (id.cell.level != 1 || id.index != 0) return std::nullopt;
    if (galaxy.isCentralBlackHole(id)) return std::nullopt;
    if (galaxy.describe(id, star).cls == StarClass::BlackHole) return std::nullopt;

    const BlockKey blk = blockOf(id.cell);
    if (!(blockWormholeCell(galaxy.seed(), blk) == id.cell)) return std::nullopt;

    const BlockKey otherBlk = pairBlock(blk);
    const CellKey otherCell = blockWormholeCell(galaxy.seed(), otherBlk);

    StarId otherId;
    Star otherStar;
    if (!validEndpoint(galaxy, otherCell, otherId, otherStar)) return std::nullopt;

    OrbitalWormhole wh;
    wh.pairId = canonicalPairId(galaxy.seed(), id, otherId, 0x4F524249545748ull);
    wh.code = formatWormholeCode(wh.pairId);
    wormholeLocalOrbit(galaxy.seed(), id.cell, wh.orbitAu, wh.posKm);
    wh.radiusKm = 2500.0;
    wh.captureRadiusKm = 2500.0;
    wh.destStar = otherId;
    wh.destStarPos = Galaxy::starPosition(otherCell, otherStar);
    double dummyAu = 0.0;
    wormholeLocalOrbit(galaxy.seed(), otherCell, dummyAu, wh.destPosKm);
    wh.destName = galaxy.starName(otherId);
    return wh;
}

dvec3 cityWormholeBodyOffsetKm(const Planet& planet) {
    const Terrain terrain(planet);
    const dvec3 up = terrain.siteDir();
    const dvec3 north = terrain.siteNorth();
    const dvec3 east = terrain.siteEast();
    // Framed high in the sky down the main city avenue, ~20 degrees above the horizon from the plaza,
    // and ~1.7 planetary radii above the surface so ships can approach and traverse cleanly in orbit.
    const dvec3 horiz = normalize(north * 0.95 + east * 0.28);
    constexpr double kElevationRad = 0.35;
    const dvec3 skyDir = normalize(up * std::sin(kElevationRad) + horiz * std::cos(kElevationRad));
    const double distFromCityKm = planet.radiusKm * 2.2;
    return up * planet.radiusKm + skyDir * distFromCityKm;
}

std::optional<OrbitalWormhole> cityOrbitalWormholeOf(const Galaxy& galaxy, const StarId& id, const std::vector<Planet>& planets) {
    if (id.cell.level != 1 || id.index != 0) return std::nullopt;
    if (galaxy.isCentralBlackHole(id)) return std::nullopt;

    // Fast path: skip the ~97.5% of systems that have no Sci-Fi Metropolis gate world.
    const Planet* host = findEligiblePlanet(galaxy, id, planets);
    if (!host) return std::nullopt;

    const BlockKey blk = cityBlockOf(id.cell);
    StarId canonId;
    Star canonStar;
    Planet canonPlanet;
    if (!findCanonicalCityHost(galaxy, blk, canonId, canonStar, canonPlanet)) return std::nullopt;
    if (!(canonId == id) || canonPlanet.index != host->index) return std::nullopt;

    const BlockKey otherBlk = pairCityBlock(blk);
    StarId destId;
    Star destStar;
    Planet destPlanet;
    if (!findCanonicalCityHost(galaxy, otherBlk, destId, destStar, destPlanet)) return std::nullopt;

    return buildCityWormhole(galaxy.seed(), id, *host, destId, destStar, destPlanet);
}

std::optional<OrbitalWormhole> cityOrbitalWormholeForPlanet(const Galaxy& galaxy, const StarId& id, const Planet& planet) {
    if (!isLandable(planet.type) || !planet.city) return std::nullopt;
    const BlockKey blk = cityBlockOf(id.cell);
    const BlockKey otherBlk = pairCityBlock(blk);
    StarId destId;
    Star destStar;
    Planet destPlanet;
    if (findCanonicalCityHost(galaxy, otherBlk, destId, destStar, destPlanet) && !(destId == id)) {
        return buildCityWormhole(galaxy.seed(), id, planet, destId, destStar, destPlanet);
    }
    // Fallback: search adjacent blocks if the paired block is outside the galactic rim.
    for (int dz = -2; dz <= 2; ++dz) {
        for (int dx = -2; dx <= 2; ++dx) {
            if (dx == 0 && dz == 0) continue;
            const BlockKey cand{blk.x + dx, blk.y, blk.z + dz};
            if (findCanonicalCityHost(galaxy, cand, destId, destStar, destPlanet) && !(destId == id)) {
                return buildCityWormhole(galaxy.seed(), id, planet, destId, destStar, destPlanet);
            }
        }
    }
    return std::nullopt;
}

}  // namespace wx
