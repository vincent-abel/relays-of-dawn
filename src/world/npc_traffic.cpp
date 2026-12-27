// Ambient NPC freighter traffic & automated outpost trade links (world/npc_traffic.h).
#include "world/npc_traffic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/hash.h"
#include "galaxy/real_stars.h"
#include "planet/civilization.h"

namespace wx {

namespace {

std::string formatCallsign(const char* prefix, int number) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s %02d", prefix, std::clamp(number, 1, 99));
    return std::string(buf);
}

// Builds two orbital transit endpoints in system meters around `planet`, safely above its
// surface and atmosphere, spanning an orbital corridor of ~70..220 km.
void makeOrbitalEndpoints(const Planet& planet, Rng& rng, dvec3& outFromM, dvec3& outToM) {
    const dvec3 centerM = planet.posKm * 1000.0;
    const double radiusM = std::max(planet.radiusKm, 500.0) * 1000.0;
    const double altM = rng.range(90000.0, 480000.0);
    const double orbitR = radiusM + altM;

    const double lon0 = rng.range(0.0, 2.0 * kPi);
    const double lat0 = rng.range(-0.45, 0.45);
    const double cosLat0 = std::cos(lat0);
    const dvec3 dir0{cosLat0 * std::cos(lon0), std::sin(lat0), cosLat0 * std::sin(lon0)};

    // Choose a tangent direction around the planet to place the second endpoint.
    const dvec3 refUp = std::fabs(dir0.y) < 0.9 ? dvec3(0.0, 1.0, 0.0) : dvec3(1.0, 0.0, 0.0);
    const dvec3 east = normalize(cross(refUp, dir0));
    const dvec3 north = normalize(cross(dir0, east));
    const double heading = rng.range(0.0, 2.0 * kPi);
    const dvec3 tangent = east * std::cos(heading) + north * std::sin(heading);

    const double chordTargetM = rng.range(70000.0, 220000.0);
    const double arcRad = std::clamp(chordTargetM / orbitR, 0.015, 0.35);
    const dvec3 dir1 = normalize(dir0 * std::cos(arcRad) + tangent * std::sin(arcRad));

    const double orbitR2 = radiusM + rng.range(90000.0, 480000.0);
    outFromM = centerM + dir0 * orbitR;
    outToM = centerM + dir1 * orbitR2;
}

void makeFallbackEndpoints(Rng& rng, dvec3& outFromM, dvec3& outToM) {
    const double baseR = 0.5 * kAuKm * 1000.0;
    const double ang = rng.range(0.0, 2.0 * kPi);
    const dvec3 base{baseR * std::cos(ang), rng.range(-50000.0, 50000.0), baseR * std::sin(ang)};
    const dvec3 dir = normalize(dvec3(rng.range(-1.0, 1.0), rng.range(-0.3, 0.3), rng.range(-1.0, 1.0)));
    const double spanM = rng.range(80000.0, 200000.0);
    outFromM = base - dir * (spanM * 0.5);
    outToM = base + dir * (spanM * 0.5);
}

}  // namespace

bool canEstablishAutomatedLink(const build::OutpostCapabilities& caps) {
    return caps.landingPadCount >= 1 && caps.beaconPylonCount >= 1;
}

std::vector<NpcFreighterRoute> generateSystemNpcTraffic(const StarSystem& sys, int activeAutomatedLinks) {
    std::vector<NpcFreighterRoute> routes;

    const uint64_t sysSeed = hashCombine(CellKeyHash{}(sys.id.cell), uint64_t(sys.id.index), 0x4E504354524146ull);
    Rng rng(sysSeed);

    const bool isSol = (sys.id == kSolStarId) || (sys.name == "Sol");

    std::vector<size_t> inhabited;
    std::vector<size_t> relays;
    std::vector<size_t> landable;
    bool hasMetropolis = false;

    for (size_t i = 0; i < sys.planets.size(); ++i) {
        const Planet& p = sys.planets[i];
        if (isLandable(p.type)) landable.push_back(i);
        if (p.gate) relays.push_back(i);

        const CivilizationProfile civ = classifyPlanet(p, false);
        const bool isLivingSettlement =
            civ.state == SettlementState::Metropolis || civ.state == SettlementState::Outpost || p.city;
        const bool isSolCoreWorld =
            isSol && isLandable(p.type) && (p.name == "Earth" || p.name == "Mars" || p.type == PlanetType::Terran);

        if (civ.state == SettlementState::Metropolis || p.city) hasMetropolis = true;
        if (isLivingSettlement || isSolCoreWorld) inhabited.push_back(i);
    }

    if (isSol || !inhabited.empty() || !relays.empty()) {
        int ambientCount = 0;
        if (isSol) {
            ambientCount = rng.rangeInt(4, 5);
        } else if (hasMetropolis) {
            ambientCount = rng.rangeInt(3, 5);
        } else {
            ambientCount = rng.rangeInt(2, 3);
        }

        const std::vector<size_t>& anchors =
            !inhabited.empty() ? inhabited : (!relays.empty() ? relays : landable);

        routes.reserve(size_t(ambientCount + std::max(0, activeAutomatedLinks)));
        for (int i = 0; i < ambientCount; ++i) {
            NpcFreighterRoute r;
            r.id = hashCombine(sysSeed, uint64_t(i + 1), 0x414D4249454E54ull);

            const Planet* anchor = nullptr;
            if (!anchors.empty()) {
                anchor = &sys.planets[anchors[size_t(i) % anchors.size()]];
            } else if (!sys.planets.empty()) {
                anchor = &sys.planets[size_t(i) % sys.planets.size()];
            }

            if (anchor) {
                makeOrbitalEndpoints(*anchor, rng, r.fromPosM, r.toPosM);
            } else {
                makeFallbackEndpoints(rng, r.fromPosM, r.toPosM);
            }

            const int num = rng.rangeInt(1, 99);
            if (isSol) {
                r.callsign = formatCallsign("SOL-FREIGHT", num);
            } else if (anchor && anchor->gate && !anchor->city) {
                r.callsign = formatCallsign("RELAY-COURIER", num);
            } else if ((i & 1) == 0) {
                r.callsign = formatCallsign("DAWN-TRADER", num);
            } else {
                r.callsign = formatCallsign("DAWN-FREIGHT", num);
            }

            r.periodSec = rng.range(240.0, 540.0);
            r.phaseOffset = rng.uniform();
            r.shipDesign = uint8_t(rng.rangeInt(0, 2));
            r.liveryId = uint8_t(rng.rangeInt(0, 5));
            r.isAutomatedPlayerLink = false;
            routes.push_back(std::move(r));
        }
    }

    const int linkCount = std::max(0, activeAutomatedLinks);
    if (linkCount > 0) {
        Rng linkRng(hashCombine(sysSeed, 0x4155544F4C494E4Bull));
        const std::vector<size_t>& shuttleAnchors =
            !landable.empty() ? landable : (!inhabited.empty() ? inhabited : relays);

        for (int i = 0; i < linkCount; ++i) {
            NpcFreighterRoute r;
            r.id = hashCombine(sysSeed, uint64_t(i + 1), 0x53485554544C45ull);
            r.callsign = formatCallsign("OUTPOST-SHUTTLE", i + 1);

            if (!shuttleAnchors.empty()) {
                const Planet& anchor = sys.planets[shuttleAnchors[size_t(i) % shuttleAnchors.size()]];
                makeOrbitalEndpoints(anchor, linkRng, r.fromPosM, r.toPosM);
            } else if (!sys.planets.empty()) {
                makeOrbitalEndpoints(sys.planets[size_t(i) % sys.planets.size()], linkRng, r.fromPosM, r.toPosM);
            } else {
                makeFallbackEndpoints(linkRng, r.fromPosM, r.toPosM);
            }

            r.periodSec = linkRng.range(240.0, 420.0);
            r.phaseOffset = linkRng.uniform();
            r.shipDesign = uint8_t(linkRng.rangeInt(0, 2));
            r.liveryId = 1;  // DawnGold for player automated outpost shuttles
            r.isAutomatedPlayerLink = true;
            routes.push_back(std::move(r));
        }
    }

    return routes;
}

NpcFreighterPose evaluateFreighterPose(const NpcFreighterRoute& route, double worldClockSec) {
    NpcFreighterPose pose;
    const dvec3 chord = route.toPosM - route.fromPosM;
    const double chordLen = length(chord);
    if (chordLen < 1e-6 || !std::isfinite(chordLen)) {
        pose.posM = route.fromPosM;
        pose.forwardDir = {0.0, 0.0, -1.0};
        pose.upDir = {0.0, 1.0, 0.0};
        pose.speedMs = 0.0;
        return pose;
    }

    const double period = std::max(route.periodSec, 1.0);
    const double rawPhase = (std::isfinite(worldClockSec) ? worldClockSec : 0.0) / period + route.phaseOffset;
    double u = std::fmod(rawPhase, 1.0);
    if (u < 0.0) u += 1.0;

    const double theta = 2.0 * kPi * u;
    const double omega = (2.0 * kPi) / period;

    const dvec3 chordDir = chord / chordLen;
    const dvec3 refUp = std::fabs(chordDir.y) < 0.9 ? dvec3(0.0, 1.0, 0.0) : dvec3(1.0, 0.0, 0.0);
    const dvec3 side = normalize(cross(chordDir, refUp));
    const dvec3 perpUp = normalize(cross(side, chordDir));

    const double sinT = std::sin(theta);
    const double cosT = std::cos(theta);

    // Smooth curved orbital ping-pong arc:
    // - hits fromPosM exactly at theta = 0 and toPosM exactly at theta = pi
    // - arches smoothly along perpUp (sin^2) and separates outbound/return lanes along side (sin)
    // - decelerates smoothly into a continuous U-turn at each endpoint (never singular)
    const double along = 0.5 * (1.0 - cosT);
    const double archAmp = chordLen * 0.12;
    const double latAmp = chordLen * 0.05;

    pose.posM = route.fromPosM + chord * along + perpUp * (archAmp * sinT * sinT) + side * (latAmp * sinT);

    const dvec3 dPosDTheta = chord * (0.5 * sinT) + perpUp * (archAmp * std::sin(2.0 * theta)) + side * (latAmp * cosT);
    const dvec3 velMs = dPosDTheta * omega;
    pose.speedMs = length(velMs);

    if (pose.speedMs > 1e-9) {
        pose.forwardDir = velMs / pose.speedMs;
    } else {
        pose.forwardDir = chordDir;
    }

    dvec3 rawUp = perpUp - pose.forwardDir * dot(perpUp, pose.forwardDir);
    if (length(rawUp) < 1e-6) {
        rawUp = refUp - pose.forwardDir * dot(refUp, pose.forwardDir);
    }
    pose.upDir = length(rawUp) > 1e-9 ? normalize(rawUp) : dvec3(0.0, 1.0, 0.0);

    return pose;
}

}  // namespace wx
