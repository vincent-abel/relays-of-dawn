// Dynamic moons, deterministic time-varying orbital motion, and solar eclipse geometry.
// Pure core module (zero GL dependencies): given the same StarSystem and worldClockSec,
// every peer computes identical moon positions and eclipse fractions.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "core/math.h"
#include "galaxy/system.h"

namespace wx {

struct MoonBody {
    std::string name;
    int parentPlanetIndex = -1;
    double orbitRadiusM = 0.0;       // orbital radius from parent centre, in metres
    double orbitPeriodSec = 3600.0;  // orbital period in game seconds (worldClockSec)
    double inclinationRad = 0.0;     // orbital plane inclination, radians (-0.18 .. +0.18)
    double initialPhaseRad = 0.0;    // orbital phase at worldClockSec == 0, radians
    double radiusM = 0.0;            // moon radius, in metres
    std::array<float, 3> albedoRgb = {0.58f, 0.57f, 0.55f};
    uint64_t seed = 0;
};

// Generates the deterministic set of major orbiting moons for a star system.
// Sol receives its iconic moons (Luna, Io, Europa, Ganymede, Enceladus, Titan);
// procedural gas/ice giants receive 1-3 moons and large terrestrial/ocean/ice worlds
// receive 0-1 moon deterministically from each planet's seed.
std::vector<MoonBody> generateSystemMoons(const StarSystem& sys);

// Evaluates a moon's position in system space (metres from the star) at worldClockSec.
// Conserves orbital radius exactly and repeats periodically every orbitPeriodSec.
dvec3 evaluateMoonPositionM(const MoonBody& moon, const dvec3& parentPosM, double worldClockSec);

// Convenience wrapper returning the moon's position in kilometres from the star.
dvec3 evaluateMoonPositionKm(const MoonBody& moon, const Planet& parent, double worldClockSec);

// Deterministic orbital displacement (in metres) around the star for a planet at worldClockSec.
// Preserves Planet::posKm as the canonical reference anchor while providing smooth orbital phase progression.
dvec3 evaluatePlanetOrbitalOffsetM(const Planet& planet, double worldClockSec);

// Computes the fraction of the star's angular disk occluded by a spherical body as seen from observerPosM.
// Returns 0.0 when unaligned, behind the observer, or farther than the star; 1.0 in total eclipse.
float evaluateSolarEclipse(const dvec3& observerPosM, const dvec3& starPosM, double starRadiusM,
                           const dvec3& occluderPosM, double occluderRadiusM);

// Evaluates the strongest solar eclipse [0.0, 1.0] at observerPosM across all moons and planets in sys.
// Pass excludePlanetIndex >= 0 when the observer is on/near that planet's surface so ordinary night
// is not mistaken for a solar eclipse.
float evaluateSystemSolarEclipse(const StarSystem& sys, const std::vector<MoonBody>& moons,
                                 const dvec3& observerPosM, double worldClockSec,
                                 int excludePlanetIndex = -1);

}  // namespace wx
