// What a walker's feet come down on, from what the game knows of the place where he stands, so that
// the ear agrees with the eye. First what is built: a structure of a parcel, the deck of a bridge,
// the ground of a town as the site renderer paves it; else the natural ground, by the shares of the
// materials the ground shader draws (Sward::shares). Evaluated once per step, it allocates nothing.
#pragma once
#include <cstdint>

#include "audio/synth.h"
#include "build/prefabs.h"
#include "core/math.h"
#include "galaxy/system.h"
#include "planet/site.h"

namespace wx {

class Terrain;

// On a structure of a parcel: of its material (BuiltLayer), in the style of the parcel.
StepSurface parcelSurface(uint8_t material, build::OutpostStyle style);
// On the deck of a bridge: planks, cobbles, a paved road, then the composite of the last era.
StepSurface bridgeSurface(CivilizationEra era);
// In a town or at a gate, at (x, z) metres of its frame: what the site's ground shows there. False
// where the country shows through, or beyond it.
bool townSurface(const Site& site, double x, double z, PlanetType type, StepSurface& out);
// The open ground at `dir` (unit, the planet's own frame), with the trodden earth of the roads and the
// fields of the settlements.
StepSurface naturalSurface(const Terrain& terrain, uint64_t planetSeed, const dvec3& dir);

}  // namespace wx
