#include "galaxy/route_planner.h"

#include <algorithm>
#include <cmath>
#include <queue>
#include <unordered_map>

#include "core/hash.h"

namespace wx {

namespace {

constexpr int kMaxExpansions = 256;
constexpr size_t kMaxBranch = 8;
constexpr double kHeuristicWeight = 1.15;
constexpr double kMinStepLy = 1e-4;

struct StarIdHash {
    size_t operator()(const StarId& id) const {
        return size_t(hashCombine(uint64_t(CellKeyHash{}(id.cell)), uint64_t(id.index)));
    }
};

struct Candidate {
    StarId id;
    Star star{};
    dvec3 pos{};
    double leg = 0.0;
    double toDest = 0.0;
};

struct SearchNode {
    StarId id;
    Star star{};
    dvec3 pos{};
    double g = 0.0;
    double leg = 0.0;
    int hops = 0;
    int parent = -1;
};

struct OpenItem {
    double f = 0.0;
    int idx = 0;
    bool operator>(const OpenItem& o) const { return f > o.f; }
};

int choosePrimaryLevel(double maxJumpLy) {
    if (maxJumpLy > 512.0) return 3;
    if (maxJumpLy > 128.0) return 2;
    if (maxJumpLy > 32.0) return 1;
    return 0;
}

}  // namespace

JumpRoute plotJumpRoute(const Galaxy& galaxy, const dvec3& startLy, const StarRecord& dest,
                        double maxJumpLy, double fuelPerLy, double currentFuel, int maxHops) {
    JumpRoute route;
    if (!(maxJumpLy > 0.0) || !std::isfinite(maxJumpLy) || maxHops <= 0) return route;

    const double rate = (std::isfinite(fuelPerLy) && fuelPerLy > 0.0) ? fuelPerLy : 0.0;
    const double directDist = length(dest.posLy - startLy);

    // Direct 1-hop route within single-jump range.
    if (directDist <= maxJumpLy + 1e-9) {
        RouteHop hop;
        hop.star = dest;
        if (hop.star.name.empty()) hop.star.name = galaxy.starName(dest.id);
        hop.legLy = directDist;
        hop.fuelCost = directDist * rate;
        route.hops.push_back(std::move(hop));
        route.totalLy = directDist;
        route.totalFuel = directDist * rate;
        route.reachable = true;
        route.needsRefuel = route.totalFuel > currentFuel + 1e-9;
        return route;
    }

    // Cannot possibly reach in maxHops if even straight-line maximum jumps fall short.
    if (maxHops <= 1 || directDist > maxJumpLy * double(maxHops) + 1e-6) return route;

    std::unordered_map<CellKey, std::vector<Star>, CellKeyHash> cellCache;
    auto getCell = [&](const CellKey& key) -> const std::vector<Star>& {
        auto it = cellCache.find(key);
        if (it != cellCache.end()) return it->second;
        return cellCache.emplace(key, galaxy.generateCell(key)).first->second;
    };

    const int primaryLevel = choosePrimaryLevel(maxJumpLy);

    auto gatherCandidates = [&](const dvec3& curPos, int level, const dvec3& center, double boxHalf,
                                int maxSpan, std::vector<Candidate>& out) {
        const CellKey mid = Galaxy::cellAt(level, center);
        const CellKey loRaw = Galaxy::cellAt(level, center - dvec3(boxHalf, boxHalf, boxHalf));
        const CellKey hiRaw = Galaxy::cellAt(level, center + dvec3(boxHalf, boxHalf, boxHalf));
        const int x0 = std::max(loRaw.x, mid.x - maxSpan);
        const int x1 = std::min(hiRaw.x, mid.x + maxSpan);
        const int y0 = std::max(loRaw.y, mid.y - maxSpan);
        const int y1 = std::min(hiRaw.y, mid.y + maxSpan);
        const int z0 = std::max(loRaw.z, mid.z - maxSpan);
        const int z1 = std::min(hiRaw.z, mid.z + maxSpan);

        for (int x = x0; x <= x1; ++x) {
            for (int y = y0; y <= y1; ++y) {
                for (int z = z0; z <= z1; ++z) {
                    const CellKey key{level, x, y, z};
                    if (!galaxy.cellInsideGalaxy(key)) continue;
                    const std::vector<Star>& stars = getCell(key);
                    for (uint32_t i = 0; i < uint32_t(stars.size()); ++i) {
                        const StarId sid{key, i};
                        if (sid == dest.id) continue;
                        const dvec3 pos = Galaxy::starPosition(key, stars[i]);
                        const double leg = length(pos - curPos);
                        if (leg <= kMinStepLy || leg > maxJumpLy) continue;
                        const double toDest = length(dest.posLy - pos);
                        if (out.size() >= kMaxBranch && toDest >= out.back().toDest) continue;
                        // Avoid duplicate StarIds when multiple passes gather into the same vector.
                        bool dup = false;
                        for (const Candidate& existing : out) {
                            if (existing.id == sid) {
                                dup = true;
                                break;
                            }
                        }
                        if (dup) continue;
                        const Candidate cand{sid, stars[i], pos, leg, toDest};
                        auto at = std::lower_bound(out.begin(), out.end(), toDest,
                                                   [](const Candidate& a, double d) { return a.toDest < d; });
                        out.insert(at, cand);
                        if (out.size() > kMaxBranch) out.pop_back();
                    }
                }
            }
        }
    };

    std::vector<SearchNode> nodes;
    nodes.reserve(256);
    nodes.push_back(SearchNode{StarId{}, Star{}, startLy, 0.0, 0.0, 0, -1});

    std::priority_queue<OpenItem, std::vector<OpenItem>, std::greater<OpenItem>> open;
    open.push({directDist * kHeuristicWeight, 0});

    std::unordered_map<StarId, double, StarIdHash> bestG;
    std::vector<Candidate> candidates;
    candidates.reserve(kMaxBranch + 1);

    int expansions = 0;
    while (!open.empty() && expansions < kMaxExpansions) {
        const OpenItem top = open.top();
        open.pop();

        const SearchNode cur = nodes[size_t(top.idx)];
        if (top.idx > 0) {
            auto it = bestG.find(cur.id);
            if (it != bestG.end() && cur.g > it->second + 1e-9) continue;
        }

        ++expansions;
        const dvec3 toGoal = dest.posLy - cur.pos;
        const double rem = length(toGoal);

        // Final hop to destination.
        if (rem <= maxJumpLy + 1e-9) {
            std::vector<int> chain;
            for (int idx = top.idx; idx > 0; idx = nodes[size_t(idx)].parent) chain.push_back(idx);
            std::reverse(chain.begin(), chain.end());

            route.hops.reserve(chain.size() + 1);
            double totalLy = 0.0;
            for (int idx : chain) {
                const SearchNode& n = nodes[size_t(idx)];
                RouteHop hop;
                hop.star = StarRecord{n.id, n.star, n.pos, galaxy.starName(n.id)};
                hop.legLy = n.leg;
                hop.fuelCost = n.leg * rate;
                totalLy += n.leg;
                route.hops.push_back(std::move(hop));
            }
            RouteHop finalHop;
            finalHop.star = dest;
            if (finalHop.star.name.empty()) finalHop.star.name = galaxy.starName(dest.id);
            finalHop.legLy = rem;
            finalHop.fuelCost = rem * rate;
            totalLy += rem;
            route.hops.push_back(std::move(finalHop));

            route.totalLy = totalLy;
            route.totalFuel = totalLy * rate;
            route.reachable = true;
            route.needsRefuel = route.totalFuel > currentFuel + 1e-9;
            return route;
        }

        // Need at least one intermediate hop plus the final hop to dest.
        const int hopsLeft = maxHops - cur.hops;
        if (hopsLeft <= 1) continue;
        if (rem > maxJumpLy * double(hopsLeft) + 1e-6) continue;

        const dvec3 dir = toGoal / rem;
        const dvec3 idealPos = cur.pos + dir * std::min(maxJumpLy * 0.90, rem);

        candidates.clear();
        gatherCandidates(cur.pos, primaryLevel, idealPos, std::min(maxJumpLy * 0.5, kCellSize[primaryLevel]), 1, candidates);

        if (primaryLevel > 0 && (candidates.empty() || candidates.front().toDest > rem - maxJumpLy * 0.25)) {
            gatherCandidates(cur.pos, primaryLevel - 1, idealPos,
                             std::min(maxJumpLy * 0.35, kCellSize[primaryLevel - 1]), 1, candidates);
        }

        if (candidates.empty() || candidates.front().toDest >= rem - 1e-4) {
            const dvec3 midPos = cur.pos + dir * (maxJumpLy * 0.5);
            gatherCandidates(cur.pos, primaryLevel, midPos, maxJumpLy * 0.55, 2, candidates);
            if (candidates.empty() && primaryLevel > 0) {
                gatherCandidates(cur.pos, 0, cur.pos, std::min(maxJumpLy, 32.0), 2, candidates);
            }
            if (candidates.empty() && primaryLevel + 1 < kLevels) {
                gatherCandidates(cur.pos, primaryLevel + 1, idealPos, kCellSize[primaryLevel + 1] * 0.5, 1, candidates);
            }
        }

        for (const Candidate& c : candidates) {
            const double newG = cur.g + c.leg;
            auto it = bestG.find(c.id);
            if (it != bestG.end() && it->second <= newG + 1e-6) continue;
            bestG[c.id] = newG;
            const int nextIdx = int(nodes.size());
            nodes.push_back(SearchNode{c.id, c.star, c.pos, newG, c.leg, cur.hops + 1, top.idx});
            open.push({newG + c.toDest * kHeuristicWeight, nextIdx});
        }
    }

    return route;
}

bool advanceRoute(JumpRoute& route, const dvec3& arrivedLy, double arrivalThresholdLy) {
    if (!route.reachable || route.hops.empty()) return false;
    const double thresh = std::max(0.0, arrivalThresholdLy);
    bool advanced = false;
    while (!route.hops.empty() && length(arrivedLy - route.hops.front().star.posLy) <= thresh) {
        route.hops.erase(route.hops.begin());
        ++route.completedHops;
        advanced = true;
    }
    if (advanced) {
        double totalLy = 0.0;
        double totalFuel = 0.0;
        for (const RouteHop& h : route.hops) {
            totalLy += h.legLy;
            totalFuel += h.fuelCost;
        }
        route.totalLy = totalLy;
        route.totalFuel = totalFuel;
    }
    return advanced;
}

std::vector<RouteSegment> buildRouteSegments(const JumpRoute& route, const dvec3& startLy, double currentFuel) {
    std::vector<RouteSegment> segments;
    if (!route.reachable || route.hops.empty()) return segments;

    const bool infiniteFuel = std::isinf(currentFuel) && currentFuel > 0.0;
    const double availFuel = std::isfinite(currentFuel) ? std::max(0.0, currentFuel) : 0.0;
    segments.reserve(route.hops.size());

    dvec3 prevPos = startLy;
    double cumulativeFuel = 0.0;
    for (size_t i = 0; i < route.hops.size(); ++i) {
        const RouteHop& hop = route.hops[i];
        const double fuel = (std::isfinite(hop.fuelCost) && hop.fuelCost > 0.0) ? hop.fuelCost : 0.0;
        cumulativeFuel += fuel;

        RouteSegment seg;
        seg.fromLy = prevPos;
        seg.toLy = hop.star.posLy;
        seg.hopIndex = int(i);
        seg.isCurrentLeg = (i == 0);
        seg.needsRefuel = !infiniteFuel && (cumulativeFuel > availFuel + 1e-9);
        seg.legLy = length(seg.toLy - seg.fromLy);
        seg.fuelCost = fuel;
        seg.starName = hop.star.name;
        segments.push_back(std::move(seg));

        prevPos = hop.star.posLy;
    }
    return segments;
}

}  // namespace wx
