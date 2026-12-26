#include "planet/step_surface.h"

#include <algorithm>
#include <cmath>

#include "planet/sward.h"
#include "planet/terrain.h"

namespace wx {

StepSurface parcelSurface(uint8_t material, build::OutpostStyle style) {
    // Brick, cut stone and lawn are what they look like; the rest of a platform is composite over
    // metal, but for the basalt of the monolith style.
    if (material == 8) return StepSurface::Grass;
    if (material == 2 || material == 3 || style == build::OutpostStyle::Monolith) return StepSurface::Stone;
    return StepSurface::Metal;
}

StepSurface bridgeSurface(CivilizationEra era) {
    switch (era) {
        case CivilizationEra::Medieval:
        case CivilizationEra::Industrial: return StepSurface::Stone;
        case CivilizationEra::SciFi: return StepSurface::Metal;
        default: return StepSurface::Wood;      // the trestle
    }
}

namespace {

// What the grass of a town is on this world: its lawn takes the colour of the country (on a desert
// sand, on an icy world snow).
StepSurface lawn(PlanetType type) {
    switch (type) {
        case PlanetType::Terran:
        case PlanetType::Ocean: return StepSurface::Grass;
        case PlanetType::Desert: return StepSurface::Sand;
        case PlanetType::Ice: return StepSurface::Snow;
        default: return StepSurface::Earth;
    }
}

// The same hash as the site shaders'.
float shaderHash(double x, double y) {
    const float s = std::sin(float(x) * 127.1f + float(y) * 311.7f) * 43758.5453f;
    return s - std::floor(s);
}

double frac(double v) { return v - std::floor(v); }

}  // namespace

// Follows the ground shader of the site renderer, but for its noise, which only frays the edges.
bool townSurface(const Site& site, double x, double z, PlanetType type, StepSurface& out) {
    const double r = std::hypot(x, z), angle = std::atan2(z, x), radius = double(site.cityRadius);
    const bool gate = site.gate;
    if (gate && gatePlatformHeightM(x, z) > 0) {
        out = StepSurface::Stone;
        return true;
    }
    if (!site.city) {
        // The slabs round a gate in the wild.
        out = StepSurface::Stone;
        return gate && r < 29.0;
    }
    double lane = 1e9;
    for (const Lane& l : site.lanes) lane = std::min(lane, laneDistance(l, x, z));
    const bool onLane = lane < 0.3;
    const double rim = radius * (0.78 + 0.14 * std::sin(3.0 * angle + double(site.lobeA)) + 0.08 * std::sin(5.0 * angle + double(site.lobeB)));
    if (site.era == CivilizationEra::Prehistoric) {
        // Beaten earth: the paths and the trodden middle, in grass.
        if (gate && r < 15.0) {
            out = StepSurface::Stone;
            return true;
        }
        out = StepSurface::Earth;
        if (onLane && r < radius * 1.3) return true;
        if (r > rim + 12.0) return false;
        const bool path = site.lanes.empty()
                              ? r < 33.0 || (gate && z < 8.0 && std::fabs(x + 2.8 * std::sin(z * 0.045)) < 3.6) || std::fabs(std::sin(angle * 3.0 + 0.6 * std::sin(r * 0.035))) < 0.22
                              : r < 10.0;
        if (!path) out = lawn(type);
        return true;
    }
    if (gate && r < kPlazaRadiusM) {
        out = StepSurface::Stone;
        return true;
    }
    const bool old = site.era == CivilizationEra::Medieval;
    const double block = double(site.block);
    const bool lanes = !site.lanes.empty();
    const bool grown = lanes && double(site.organicRadius) > radius;
    const double organic = lanes ? organicEdgeM(site, angle) : 0.0;
    // Beyond the houses only the roads go on.
    const bool inside = grown ? r < radius * 0.575 || (lane < 18.0 && r < radius * 0.9) : r < rim + 14.0;
    if (!inside) {
        out = StepSurface::Earth;
        return onLane && r < radius * 1.21;
    }
    const bool core = lanes && r < organic;
    if (block < 40.0 || core) {
        // A village or the old core of a town: trodden earth between gardens, the lanes of a town paved.
        out = lawn(type);
        if (lanes) {
            if (onLane) out = lane < 0 && block >= 40.0 ? StepSurface::Stone : StepSurface::Earth;
            else if (block >= 40.0 && lane < 18.0) out = StepSurface::Earth;
        } else {
            const double lotX = std::floor(x / block + 0.5), lotZ = std::floor(z / block + 0.5);
            const double bx = x + 4.0 * std::sin(z * 0.07 + lotX), bz = z + 4.0 * std::sin(x * 0.06 + lotZ);
            const double wx = std::fabs(frac(bx / block) - 0.5) * block, wz = std::fabs(frac(bz / block) - 0.5) * block;
            if (std::min(wx, wz) < 1.9) out = StepSurface::Earth;
        }
        return true;
    }
    // The blocks of a town. Distances to the street are measured as in blocks of 64 m.
    const bool avenue = gate && std::fabs(x) < 40.0 && z < 0 && z > -std::min(420.0, radius * 0.55);
    const double across = std::min(std::fabs(frac(x / block) - 0.5), std::fabs(frac(z / block) - 0.5)) * 64.0;
    out = StepSurface::Stone;
    if (lanes && onLane) {
        if (old) out = StepSurface::Earth;     // the road out of the old core
        return true;
    }
    if (avenue || across < 6.5) return true;
    if (across < 10.0) {
        if (old) out = StepSurface::Earth;     // the packed verge
        return true;
    }
    // Inside a block: a lawn or a paved yard, crossed by its diagonal paths.
    const double lotX = std::floor(x / block + 0.5), lotZ = std::floor(z / block + 0.5);
    const double lx = x - lotX * block, lz = z - lotZ * block;
    const double green = old ? 0.65 : site.era == CivilizationEra::Industrial ? (gate ? 0.20 : 0.42) : 0.48;
    const bool path = std::fabs(lx + lz) < 1.2 || std::fabs(lx - lz) < 1.2;
    if (!path && double(shaderHash(lotX * 1.37 + 5.0, lotZ * 1.37 + 5.0)) < green) out = lawn(type);
    return true;
}

double stepLengthM(double paceMS) { return 0.74 * std::sqrt(std::max(paceMS, 0.5)); }

StepSurface naturalSurface(const Terrain& terrain, uint64_t planetSeed, const dvec3& dir) {
    const SettlementMap& towns = terrain.settlements();
    const SettlementGround ground = towns.groundAt(dir);
    if (ground == SettlementGround::Built || ground == SettlementGround::Road || ground == SettlementGround::Field) return StepSurface::Earth;
    if (towns.countryRoadM(dir) < 0) return StepSurface::Earth;

    double h = 0, water = 0;
    const Terrain::Cover cover = terrain.cover(dir, kMaxOctaves, h, water);
    const PlanetType type = terrain.type();
    if (type == PlanetType::Lava) return StepSurface::Stone;
    // Under water: the frozen seas bear a walker; elsewhere it is the sand of the bed.
    if (water > h && terrain.hasSea()) return std::fabs(dir.y) > double(terrain.layers().seaIceLatitude) ? StepSurface::Snow : StepSurface::Sand;
    // The steepness the ground shader sees, from two neighbours 1.6 m off.
    const double radiusKm = terrain.radiusKm(), step = 0.0016 / radiusKm;
    const dvec3 east = normalize(cross(std::fabs(dir.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0), dir)), north = cross(dir, east);
    const dvec3 e = normalize(dir + east * step), n = normalize(dir + north * step);
    const dvec3 at = dir * (radiusKm + h);
    const dvec3 nrm = normalize(cross(e * (radiusKm + terrain.rawHeight(e, kMaxOctaves)) - at, n * (radiusKm + terrain.rawHeight(n, kMaxOctaves)) - at));
    const double slope = 1.0 - std::fabs(dot(nrm, dir));

    const Sward::GroundShares share = Sward::shares(terrain, planetSeed, dir, h, water, slope, double(cover.dry), double(cover.bare));
    const double most = std::max({share.main, share.rock, share.second, share.snow});
    const bool green = type == PlanetType::Terran || type == PlanetType::Ocean;
    if (most == share.snow) return StepSurface::Snow;
    if (most == share.rock) return StepSurface::Stone;
    // The second material: sand on a living world (the beaches, wet or dry), stones and dust elsewhere.
    if (most == share.second) return green ? StepSurface::Sand : StepSurface::Earth;
    switch (type) {
        // Under the woods the ground is leaf litter and earth.
        case PlanetType::Terran:
        case PlanetType::Ocean: return cover.forest > 0.6f ? StepSurface::Earth : StepSurface::Grass;
        case PlanetType::Desert: return StepSurface::Sand;
        case PlanetType::Ice: return StepSurface::Snow;
        default: return StepSurface::Earth;
    }
}

}  // namespace wx
