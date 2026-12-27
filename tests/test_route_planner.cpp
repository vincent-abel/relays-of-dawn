// Unit tests for the multi-hop galactic route planner (galaxy/route_planner.h).
#include <chrono>
#include <cmath>
#include <cstdio>

#include "galaxy/galaxy.h"
#include "galaxy/real_stars.h"
#include "galaxy/route_planner.h"
#include "galaxy/universe.h"

using namespace wx;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

namespace {

// Finds a real or procedural star closest to `approxPos` in `galaxy`.
StarRecord findStarNear(const Galaxy& galaxy, const dvec3& approxPos, int level = 1) {
    const CellKey c = Galaxy::cellAt(level, approxPos);
    StarRecord best;
    double bestDist = 1e18;
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dz = -1; dz <= 1; ++dz) {
                const CellKey key{level, c.x + dx, c.y + dy, c.z + dz};
                const std::vector<Star> stars = galaxy.generateCell(key);
                for (uint32_t i = 0; i < uint32_t(stars.size()); ++i) {
                    const dvec3 pos = Galaxy::starPosition(key, stars[i]);
                    const double d = length(pos - approxPos);
                    if (d < bestDist) {
                        bestDist = d;
                        const StarId sid{key, i};
                        best = StarRecord{sid, stars[i], pos, galaxy.starName(sid)};
                    }
                }
            }
        }
    }
    return best;
}

}  // namespace

int main() {
    Universe universe(42);
    const Galaxy milky(universe.home().params);
    const dvec3 start = kSolGalacticPos;

    // 1. Direct 1-hop route within maxJumpLy.
    {
        const StarRecord nearDest = findStarNear(milky, start + dvec3(18.0, 2.0, 12.0), 0);
        CHECK(!nearDest.name.empty());
        const double dist = length(nearDest.posLy - start);
        CHECK(dist > 0.0 && dist < 60.0);

        const JumpRoute r = plotJumpRoute(milky, start, nearDest, 100.0, 0.1, 50.0);
        CHECK(r.reachable);
        CHECK(r.hops.size() == 1);
        CHECK(r.completedHops == 0);
        CHECK(!r.needsRefuel);
        CHECK(std::fabs(r.totalLy - dist) < 1e-6);
        CHECK(std::fabs(r.totalFuel - dist * 0.1) < 1e-6);
        if (!r.hops.empty()) {
            CHECK(r.hops[0].star.id == nearDest.id);
            CHECK(std::fabs(r.hops[0].legLy - dist) < 1e-6);
            CHECK(std::fabs(r.hops[0].fuelCost - dist * 0.1) < 1e-6);
        }
    }

    // 2. Multi-hop route across > maxJumpLy where every leg satisfies legLy <= maxJumpLy.
    {
        const StarRecord farDest = findStarNear(milky, start + dvec3(140.0, 5.0, 95.0), 1);
        CHECK(!farDest.name.empty());
        const double directDist = length(farDest.posLy - start);
        const double maxJumpLy = 50.0;
        CHECK(directDist > maxJumpLy * 2.5);

        const auto t0 = std::chrono::steady_clock::now();
        const JumpRoute r = plotJumpRoute(milky, start, farDest, maxJumpLy, 0.1, 100.0, 16);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("route_planner: %.1f Ly route -> %zu hops (total %.1f Ly) in %.2f ms\n",
                    directDist, r.hops.size(), r.totalLy, ms);

        CHECK(r.reachable);
        CHECK(r.hops.size() >= 3 && r.hops.size() <= 16);
        CHECK(r.totalLy >= directDist - 1e-6);
        CHECK(!r.needsRefuel);
        CHECK(ms < 50.0);

        dvec3 prev = start;
        double sumLy = 0.0;
        double sumFuel = 0.0;
        for (size_t i = 0; i < r.hops.size(); ++i) {
            const RouteHop& hop = r.hops[i];
            const double actualLeg = length(hop.star.posLy - prev);
            CHECK(hop.legLy <= maxJumpLy + 1e-6);
            CHECK(actualLeg <= maxJumpLy + 1e-6);
            CHECK(std::fabs(actualLeg - hop.legLy) < 1e-6);
            CHECK(std::fabs(hop.fuelCost - hop.legLy * 0.1) < 1e-6);
            CHECK(!hop.star.name.empty());
            // Intermediate stars must exist in the galaxy.
            if (i + 1 < r.hops.size()) {
                const auto cell = milky.generateCell(hop.star.id.cell);
                CHECK(hop.star.id.index < cell.size());
            }
            sumLy += hop.legLy;
            sumFuel += hop.fuelCost;
            prev = hop.star.posLy;
        }
        CHECK(std::fabs(sumLy - r.totalLy) < 1e-6);
        CHECK(std::fabs(sumFuel - r.totalFuel) < 1e-6);
        if (!r.hops.empty()) CHECK(r.hops.back().star.id == farDest.id);
    }

    // 3. Long-range multi-hop route (400+ Ly with 120 Ly maxJumpLy).
    {
        const StarRecord longDest = findStarNear(milky, start + dvec3(320.0, -20.0, 260.0), 2);
        CHECK(!longDest.name.empty());
        const double maxJumpLy = 120.0;
        const JumpRoute r = plotJumpRoute(milky, start, longDest, maxJumpLy, 0.1, 100.0, 16);
        CHECK(r.reachable);
        CHECK(r.hops.size() >= 3);
        for (const RouteHop& hop : r.hops) CHECK(hop.legLy <= maxJumpLy + 1e-6);
    }

    // 4. needsRefuel flag accuracy and advanceRoute progression.
    {
        const StarRecord dest = findStarNear(milky, start + dvec3(110.0, 0.0, 60.0), 1);
        const double maxJumpLy = 45.0;
        const JumpRoute lowFuel = plotJumpRoute(milky, start, dest, maxJumpLy, 0.2, 5.0, 16);
        CHECK(lowFuel.reachable);
        CHECK(lowFuel.totalFuel > 5.0);
        CHECK(lowFuel.needsRefuel);

        JumpRoute prog = plotJumpRoute(milky, start, dest, maxJumpLy, 0.1, 100.0, 16);
        CHECK(prog.reachable);
        CHECK(!prog.needsRefuel);
        const size_t initialHops = prog.hops.size();
        CHECK(initialHops >= 2);

        // Arriving far from the next hop does not advance the route.
        CHECK(!advanceRoute(prog, start));
        CHECK(prog.hops.size() == initialHops);
        CHECK(prog.completedHops == 0);

        // Step through each hop in order.
        for (size_t step = 0; step < initialHops; ++step) {
            const double beforeLy = prog.totalLy;
            const dvec3 wp = prog.hops.front().star.posLy;
            CHECK(advanceRoute(prog, wp + dvec3(0.05, 0.0, 0.0)));
            CHECK(prog.completedHops == int(step + 1));
            CHECK(prog.hops.size() == initialHops - step - 1);
            CHECK(prog.totalLy < beforeLy + 1e-9);
        }
        CHECK(prog.hops.empty());
        CHECK(std::fabs(prog.totalLy) < 1e-9);
        CHECK(std::fabs(prog.totalFuel) < 1e-9);
        CHECK(!advanceRoute(prog, dest.posLy));
    }

    // 5. Graceful reachable = false when maxJumpLy is impossibly tiny or invalid.
    {
        const StarRecord dest = findStarNear(milky, start + dvec3(80.0, 0.0, 0.0), 1);
        const JumpRoute tiny = plotJumpRoute(milky, start, dest, 0.01, 0.1, 100.0, 16);
        CHECK(!tiny.reachable);
        CHECK(tiny.hops.empty());

        const JumpRoute zero = plotJumpRoute(milky, start, dest, 0.0, 0.1, 100.0, 16);
        CHECK(!zero.reachable);

        const JumpRoute neg = plotJumpRoute(milky, start, dest, -10.0, 0.1, 100.0, 16);
        CHECK(!neg.reachable);

        const JumpRoute fewHops = plotJumpRoute(milky, start, dest, 20.0, 0.1, 100.0, 2);
        CHECK(!fewHops.reachable);
    }

    if (failures == 0) std::printf("route_planner: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
