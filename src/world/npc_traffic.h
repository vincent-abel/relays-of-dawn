// Ambient NPC freighter traffic & automated outpost trade links.
// Pure deterministic C++20 (lives in wx_core) with zero graphics dependencies.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "build/outpost_ops.h"
#include "core/math.h"
#include "galaxy/system.h"

namespace wx {

inline constexpr int64_t kAutomatedTradeLinkCost = 500;
inline constexpr double kAutomatedTradeLinkYieldBonus = 1.40;

struct NpcFreighterRoute {
    uint64_t id = 0;
    std::string callsign;
    dvec3 fromPosM{};
    dvec3 toPosM{};
    double periodSec = 300.0;
    double phaseOffset = 0.0;  // [0, 1)
    uint8_t shipDesign = 0;    // 0..2
    uint8_t liveryId = 0;      // 0..5
    bool isAutomatedPlayerLink = false;
};

struct NpcFreighterPose {
    dvec3 posM{};
    dvec3 forwardDir{0.0, 0.0, -1.0};
    dvec3 upDir{0.0, 1.0, 0.0};
    double speedMs = 0.0;
};

// Returns true when an outpost has both a LandingPad and a BeaconPylon,
// making it eligible to establish an Automated Outpost Trade Link.
bool canEstablishAutomatedLink(const build::OutpostCapabilities& caps);

// Deterministically generates ambient NPC freighter routes for systems with living
// settlements (Sci-Fi Metropolis / Outpost / Dawn Relay / Sol), plus one dedicated
// "OUTPOST-SHUTTLE" route per active automated player outpost link in the system.
std::vector<NpcFreighterRoute> generateSystemNpcTraffic(const StarSystem& sys, int activeAutomatedLinks = 0);

// Evaluates a freighter's 3D position, orientation basis vectors, and instantaneous speed
// along a smooth curved orbital ping-pong arc, 100% deterministic from worldClockSec.
NpcFreighterPose evaluateFreighterPose(const NpcFreighterRoute& route, double worldClockSec);

}  // namespace wx
