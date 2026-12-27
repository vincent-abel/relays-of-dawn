// Multi-hop galactic route planner.
//
// Plots a sequence of star-to-star hyperdrive jumps across a Galaxy when a destination lies beyond
// single-jump range. Pure core module with no graphics dependencies.
#pragma once

#include <string>
#include <vector>

#include "core/math.h"
#include "galaxy/galaxy.h"

namespace wx {

struct StarRecord {
    StarId id;
    Star star{};
    dvec3 posLy{};
    std::string name;
};

struct RouteHop {
    StarRecord star;
    double legLy = 0.0;
    double fuelCost = 0.0;
};

struct JumpRoute {
    std::vector<RouteHop> hops;
    double totalLy = 0.0;
    double totalFuel = 0.0;
    bool reachable = false;
    bool needsRefuel = false;
    int completedHops = 0;
};

struct RouteSegment {
    dvec3 fromLy{};
    dvec3 toLy{};
    int hopIndex = 0;
    bool isCurrentLeg = false;
    bool needsRefuel = false;
    double legLy = 0.0;
    double fuelCost = 0.0;
    std::string starName;
};

// Plots a route from `startLy` to `dest` where every leg is <= `maxJumpLy`.
// Uses a bounded corridor A* search over procedural/real stars in `galaxy`.
JumpRoute plotJumpRoute(const Galaxy& galaxy, const dvec3& startLy, const StarRecord& dest,
                        double maxJumpLy, double fuelPerLy, double currentFuel, int maxHops = 16);

// Pops completed leading hops when the ship arrives near the current waypoint.
// Returns true if at least one hop was completed.
bool advanceRoute(JumpRoute& route, const dvec3& arrivedLy, double arrivalThresholdLy = 1.0);

// Converts an active route into ordered visual segments starting from `startLy`.
// Marks each leg with `isCurrentLeg` (hopIndex == 0) and `needsRefuel` when cumulative
// fuel cost up to and including that leg exceeds `currentFuel`.
std::vector<RouteSegment> buildRouteSegments(const JumpRoute& route, const dvec3& startLy, double currentFuel);

}  // namespace wx
