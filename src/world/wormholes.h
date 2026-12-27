// Deterministic rare stable orbital wormholes: bijectively paired between star systems
// across the galaxy, stabilized low-orbit City Wormholes above select advanced Sci-Fi
// metropolises, and free-floating traversable Space Wormholes with shareable Crockford
// Base32 codes (WH-XXXX-XXXX). Pure functions of the universe/galaxy seed and star IDs.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/math.h"
#include "galaxy/galaxy.h"
#include "galaxy/route_planner.h"
#include "galaxy/universe.h"

namespace wx {

struct Planet;

inline constexpr double kSpaceWormholeVisualRadiusM = 2800.0;
inline constexpr double kSpaceWormholeCaptureRadiusM = 4200.0;
inline constexpr double kSpaceWormholeMinDestLy = 80.0;
inline constexpr double kSpaceWormholeMaxDestLy = 450.0;
inline constexpr int64_t kWormholeFirstTraversalCredits = 120;
inline constexpr int kWormholeFirstTraversalXp = 60;

struct SpaceWormhole {
    uint64_t pairId = 0;                                 // unique deterministic pairing ID
    std::string code;                                    // immutable Crockford Base32 code, e.g. "WH-XXXX-XXXX"
    dvec3 localPosM;                                     // free-floating orbital position in system, metres
    double radiusM = kSpaceWormholeVisualRadiusM;        // visual throat radius, metres (2800 m)
    double captureRadiusM = kSpaceWormholeCaptureRadiusM;// traversal capture radius, metres (4200 m)
    dvec3 destSystemPosLy;                               // destination system coordinates (80-450 Ly away)
    StarId destStarId;                                   // paired destination star ID
    GalaxyCell destGalaxy;                               // destination galaxy cell
    std::string destName;                                // destination star name
};

struct OrbitalWormhole {
    uint64_t pairId = 0;         // unique deterministic pairing ID
    std::string code;            // immutable Crockford Base32 code ("WH-XXXX-XXXX")
    dvec3 posKm;                 // position relative to the local star, km (at world clock 0)
    double radiusKm = 2500.0;    // visual/throat radius, km
    double captureRadiusKm = 0.0;// traversal capture radius, km (0 => falls back to radiusKm)
    double orbitAu = 0.0;        // orbital distance from the local star, AU
    StarId destStar;             // paired destination star
    GalaxyCell destGalaxy;       // destination galaxy cell
    dvec3 destStarPos;           // destination star galactic position, ly
    dvec3 destPosKm;             // paired wormhole position relative to destStar, km
    std::string destName;        // destination star/world name
    bool cityOrbital = false;    // true when stabilized in low orbit above an advanced Sci-Fi metropolis
    bool spaceWormhole = false;  // true when generated as a free-floating SpaceWormhole
    int hostPlanet = -1;         // planet index hosting this city orbital wormhole (-1 for deep-system)
    int destPlanet = -1;         // paired destination planet index (-1 for deep-system)
    dvec3 localOffsetKm;         // geostationary offset from host planet centre in planet's body frame, km
};

// Formats a deterministic pairing ID into an immutable Crockford Base32 code ("WH-XXXX-XXXX").
std::string formatWormholeCode(uint64_t pairId);

// Returns true iff `code` matches the strict "WH-XXXX-XXXX" Crockford Base32 format.
bool isValidWormholeCode(const std::string& code);

// Returns the deterministic free-floating Space Wormhole in `star`'s system if one exists (~10% of
// systems, plus guaranteed presence in Sol and Sol's immediate neighbour in the Milky Way).
std::optional<SpaceWormhole> spaceWormholeInSystem(uint64_t universeSeed, const StarRecord& star,
                                                   const Galaxy& galaxy, const GalaxyCell& galaxyCell = {});

// Adapts a SpaceWormhole into the unified OrbitalWormhole representation used by StarSystem.
OrbitalWormhole toOrbitalWormhole(const SpaceWormhole& sw);

// Returns the stable deep-system orbital wormhole in `id`'s system if one exists, or std::nullopt.
// Pairing is guaranteed bijective: if A pairs with B, then B pairs with A (and A != B).
std::optional<OrbitalWormhole> orbitalWormholeOf(const Galaxy& galaxy, const StarId& id, const Star& star);

// Geostationary body-frame offset (from planet centre, km) for a stabilized low-orbit City Wormhole
// visible high in the sky above the city plaza and safely outside the atmosphere.
dvec3 cityWormholeBodyOffsetKm(const Planet& planet);

// Returns a stabilized low-orbit City Wormhole for an eligible advanced Sci-Fi Metropolis in `id`'s
// system (Earth/Sol hub or a deterministic subset of natural Sci-Fi Metropolis gate worlds),
// bijectively paired to another distant advanced Sci-Fi Metropolis.
std::optional<OrbitalWormhole> cityOrbitalWormholeOf(const Galaxy& galaxy, const StarId& id, const std::vector<Planet>& planets);

// Builds a deterministic low-orbit City Wormhole above `planet` paired to a distant advanced
// Sci-Fi Metropolis (used when CLI era/state overrides promote a city to Sci-Fi Metropolis).
std::optional<OrbitalWormhole> cityOrbitalWormholeForPlanet(const Galaxy& galaxy, const StarId& id, const Planet& planet);

}  // namespace wx
