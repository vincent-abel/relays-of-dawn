// Unit & integration tests for multiplayer co-op relay reignition and visitor-open outpost landing pads.
#include <cstdio>
#include <string>
#include <vector>

#include "build/outpost_ops.h"
#include "galaxy/galaxy.h"
#include "galaxy/system.h"
#include "galaxy/universe.h"
#include "net/client.h"
#include "net/protocol.h"
#include "planet/site.h"
#include "server/server.h"
#include "world/gameplay.h"
#include "world/gate_state.h"
#include "world/reputation.h"

using namespace wx;
using namespace wx::net;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

namespace {

void pump(server::GameServer& srv, std::vector<NetClient*> clients, int rounds = 20) {
    for (int i = 0; i < rounds; ++i) {
        srv.step(5);
        for (NetClient* c : clients) c->poll(0.016);
    }
}

void testProtocolRoundTrips() {
    CHECK(kProtoVersion >= 9);
    CHECK(uint16_t(MsgType::RelayCoopBonus) == 85);
    CHECK(uint16_t(MsgType::VisitorRefuel) == 86);
    CHECK(uint16_t(MsgType::VisitorTip) == 87);

    const PlanetKey pk{{0, 0, 0}, {{1, 398, 2, -1}, 4}, 2};

    // RelayCoopBonus round-trip (payload + frame).
    {
        RelayCoopBonusMsg in;
        in.planet = pk;
        in.activatorId = 42;
        in.activatorName = "Ada";
        in.participants = 3;
        in.bonusCredits = 250;
        in.bonusXp = 100;

        const std::vector<uint8_t> payload = encodeRelayCoopBonus(in);
        const std::vector<uint8_t> frame = encodeFrame(MsgType::RelayCoopBonus, payload);
        MsgType decodedType = MsgType::Hello;
        std::vector<uint8_t> decodedPayload;
        size_t consumed = 0;
        CHECK(tryDecodeFrame(frame.data(), frame.size(), decodedType, decodedPayload, consumed) == FrameStatus::Ok);
        CHECK(decodedType == MsgType::RelayCoopBonus);
        CHECK(consumed == frame.size());

        RelayCoopBonusMsg out;
        CHECK(decodeRelayCoopBonus(decodedPayload.data(), decodedPayload.size(), out));
        CHECK(out.planet == in.planet);
        CHECK(out.activatorId == 42);
        CHECK(out.activatorName == "Ada");
        CHECK(out.participants == 3);
        CHECK(out.bonusCredits == 250);
        CHECK(out.bonusXp == 100);

        // Truncated payload must fail.
        RelayCoopBonusMsg bad;
        CHECK(!decodeRelayCoopBonus(decodedPayload.data(), decodedPayload.size() - 1, bad));

        // Negative credits/XP must fail.
        RelayCoopBonusMsg neg = in;
        neg.bonusCredits = -10;
        const std::vector<uint8_t> negBuf = encodeRelayCoopBonus(neg);
        CHECK(!decodeRelayCoopBonus(negBuf.data(), negBuf.size(), bad));
    }

    // VisitorRefuel round-trip (payload + frame).
    {
        VisitorRefuelMsg in{pk, 9001, 77};
        const std::vector<uint8_t> payload = encodeVisitorRefuel(in);
        const std::vector<uint8_t> frame = encodeFrame(MsgType::VisitorRefuel, payload);
        MsgType decodedType = MsgType::Hello;
        std::vector<uint8_t> decodedPayload;
        size_t consumed = 0;
        CHECK(tryDecodeFrame(frame.data(), frame.size(), decodedType, decodedPayload, consumed) == FrameStatus::Ok);
        CHECK(decodedType == MsgType::VisitorRefuel);
        CHECK(consumed == frame.size());

        VisitorRefuelMsg out;
        CHECK(decodeVisitorRefuel(decodedPayload.data(), decodedPayload.size(), out));
        CHECK(out.planet == in.planet);
        CHECK(out.parcelId == 9001);
        CHECK(out.ownerId == 77);

        VisitorRefuelMsg bad;
        CHECK(!decodeVisitorRefuel(decodedPayload.data(), decodedPayload.size() - 2, bad));
    }

    // VisitorTip round-trip (payload + frame).
    {
        VisitorTipMsg in{pk, 9001, "Kai", 25};
        const std::vector<uint8_t> payload = encodeVisitorTip(in);
        const std::vector<uint8_t> frame = encodeFrame(MsgType::VisitorTip, payload);
        MsgType decodedType = MsgType::Hello;
        std::vector<uint8_t> decodedPayload;
        size_t consumed = 0;
        CHECK(tryDecodeFrame(frame.data(), frame.size(), decodedType, decodedPayload, consumed) == FrameStatus::Ok);
        CHECK(decodedType == MsgType::VisitorTip);
        CHECK(consumed == frame.size());

        VisitorTipMsg out;
        CHECK(decodeVisitorTip(decodedPayload.data(), decodedPayload.size(), out));
        CHECK(out.planet == in.planet);
        CHECK(out.parcelId == 9001);
        CHECK(out.visitorName == "Kai");
        CHECK(out.tipCredits == 25);

        VisitorTipMsg bad;
        CHECK(!decodeVisitorTip(decodedPayload.data(), decodedPayload.size() - 1, bad));

        VisitorTipMsg neg = in;
        neg.tipCredits = -5;
        const std::vector<uint8_t> negBuf = encodeVisitorTip(neg);
        CHECK(!decodeVisitorTip(negBuf.data(), negBuf.size(), bad));
    }
}

void testCoopBonusCalculation() {
    const RelayCoopReward r0 = computeRelayCoopBonus(0);
    CHECK(!r0.eligible && r0.participants == 0 && r0.bonusCredits == 0 && r0.bonusXp == 0);

    const RelayCoopReward r1 = computeRelayCoopBonus(1);
    CHECK(!r1.eligible && r1.participants == 1 && r1.bonusCredits == 0 && r1.bonusXp == 0);

    const RelayCoopReward r2 = computeRelayCoopBonus(2);
    CHECK(r2.eligible && r2.participants == 2 && r2.bonusCredits == 250 && r2.bonusXp == 100);

    const RelayCoopReward r4 = computeRelayCoopBonus(4);
    CHECK(r4.eligible && r4.participants == 4 && r4.bonusCredits == 250 && r4.bonusXp == 100);

    const RelayCoopReward rCap = computeRelayCoopBonus(300);
    CHECK(rCap.eligible && rCap.participants == 255 && rCap.bonusCredits == 250 && rCap.bonusXp == 100);

    ExplorerStats stats;
    stats.xp = 200;
    const ReputationAward award = awardRelayCoopBonus(stats, r2.bonusXp, r2.bonusCredits);
    CHECK(stats.xp == 300);
    CHECK(award.xpDelta == 100);
    CHECK(award.creditBounty == 250);
    CHECK(award.rankedUp);
    CHECK(award.oldRank == 0 && award.newRank == 1);
}

void testVisitorPadEligibility() {
    ParcelRecord otherParcel;
    otherParcel.id = 10;
    otherParcel.ownerId = 200;
    otherParcel.ownerName = "Ada";

    ParcelRecord ownParcel;
    ownParcel.id = 11;
    ownParcel.ownerId = 100;
    ownParcel.ownerName = "Kai";

    const build::OutpostCapabilities withPad = build::capabilitiesFromCounts(1, 0, 0, 1, 0);
    const build::OutpostCapabilities withoutPad = build::capabilitiesFromCounts(1, 1, 0, 0, 0);

    // Offline never counts as visitor outpost.
    CHECK(!build::isVisitorOutpost(otherParcel, 100, false));
    CHECK(!build::canVisitorLandingPadRefuel(otherParcel, withPad, 100, false, 20.0, 100.0, 20.0, 0.0));

    // Own parcel is not a visitor outpost.
    CHECK(!build::isVisitorOutpost(ownParcel, 100, true));
    CHECK(!build::canVisitorLandingPadRefuel(ownParcel, withPad, 100, true, 20.0, 100.0, 20.0, 0.0));

    // Other player's parcel without LandingPad is not eligible.
    CHECK(build::isVisitorOutpost(otherParcel, 100, true));
    CHECK(!build::canVisitorLandingPadRefuel(otherParcel, withoutPad, 100, true, 20.0, 100.0, 20.0, 0.0));

    // Full tank or cooldown blocks refuel.
    CHECK(!build::canVisitorLandingPadRefuel(otherParcel, withPad, 100, true, 99.5, 100.0, 20.0, 0.0));
    CHECK(!build::canVisitorLandingPadRefuel(otherParcel, withPad, 100, true, 20.0, 100.0, 2.0, 0.0));

    // Low fuel, off cooldown, online, other owner, has LandingPad -> eligible!
    CHECK(build::canVisitorLandingPadRefuel(otherParcel, withPad, 100, true, 40.0, 100.0, 20.0, 0.0));
}

bool findDormantGate(uint64_t seed, const PlanetKey& hub, PlanetKey& outGate) {
    Universe u(seed);
    const GalaxyDesc homeDesc = u.home();
    const Galaxy g(homeDesc.params);
    for (int dx = -4; dx <= 4; ++dx) {
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dz = -4; dz <= 4; ++dz) {
                const CellKey cell{1, 398 + dx, dy, dz};
                const std::vector<Star> stars = g.generateCell(cell);
                for (uint32_t si = 0; si < stars.size(); ++si) {
                    const StarId sid{cell, si};
                    const StarSystem sys = generateSystem(g, sid, stars[si]);
                    for (const Planet& p : sys.planets) {
                        if (!p.gate) continue;
                        const PlanetKey pk{homeDesc.cell, sid, p.index};
                        if (!gateLitAtStart(seed, pk, hub)) {
                            outGate = pk;
                            return true;
                        }
                    }
                }
            }
        }
    }
    return false;
}

void testServerCoopRelayAndVisitorRefuel() {
    server::GameServer srv;
    server::ServerConfig cfg;
    cfg.bindHost = "127.0.0.1";
    cfg.port = 0;
    cfg.dbPath = ":memory:";
    std::string err;
    CHECK(srv.start(cfg, err));
    const uint16_t port = srv.localPort();
    CHECK(port != 0);

    NetClient ada;
    NetClient kai;
    CHECK(ada.connect("127.0.0.1", port, "Ada", 0, err));
    CHECK(kai.connect("127.0.0.1", port, "Kai", 1, err));
    pump(srv, {&ada, &kai}, 30);
    CHECK(ada.state() == ConnectionState::Connected);
    CHECK(kai.state() == ConnectionState::Connected);

    // 1) Co-op Relay Reignition: put both Ada and Kai in the same star system containing a dormant gate.
    PlanetKey dormantGate;
    CHECK(findDormantGate(srv.store().seed(), srv.hubPlanet(), dormantGate));

    RemotePlayerState ps;
    ps.zone = ZoneKey{dormantGate.galaxy, true, dormantGate.star, dormantGate.planet};
    ada.sendPlayerState(ps);
    kai.sendPlayerState(ps);
    pump(srv, {&ada, &kai}, 20);
    (void)ada.drainChat();
    (void)kai.drainChat();
    (void)ada.drainRelayCoopBonuses();
    (void)kai.drainRelayCoopBonuses();

    // Not without a core in the hold.
    CHECK(ada.installCore(dormantGate) != 0);
    pump(srv, {&ada, &kai}, 15);
    CHECK(srv.store().getOrCreateWallet(ada.localPlayerId()).credits == 1000);
    CHECK(srv.store().addCores(ada.localPlayerId(), play::kCoresPerGate));
    for (int i = 0; i < play::kCoresPerGate; ++i) {
        CHECK(ada.installCore(dormantGate) != 0);
        pump(srv, {&ada, &kai}, 15);
    }

    const std::vector<ChatMessage> adaChat = ada.drainChat();
    const std::vector<ChatMessage> kaiChat = kai.drainChat();
    bool adaGotAnnounce = false;
    bool kaiGotAnnounce = false;
    for (const ChatMessage& m : adaChat) {
        if (m.senderName == "[Dawn Network]" && m.global && m.text.find("Ada reignited a Dawn Relay in ") != std::string::npos) {
            adaGotAnnounce = true;
        }
    }
    for (const ChatMessage& m : kaiChat) {
        if (m.senderName == "[Dawn Network]" && m.global && m.text.find("Ada reignited a Dawn Relay in ") != std::string::npos) {
            kaiGotAnnounce = true;
        }
    }
    CHECK(adaGotAnnounce);
    CHECK(kaiGotAnnounce);

    const std::vector<RelayCoopBonusMsg> adaBonuses = ada.drainRelayCoopBonuses();
    const std::vector<RelayCoopBonusMsg> kaiBonuses = kai.drainRelayCoopBonuses();
    CHECK(adaBonuses.size() == 1);
    CHECK(kaiBonuses.size() == 1);
    if (!adaBonuses.empty()) {
        CHECK(adaBonuses[0].planet == dormantGate);
        CHECK(adaBonuses[0].activatorId == ada.localPlayerId());
        CHECK(adaBonuses[0].activatorName == "Ada");
        CHECK(adaBonuses[0].participants == 2);
        CHECK(adaBonuses[0].bonusCredits == 250);
        CHECK(adaBonuses[0].bonusXp == 100);
    }
    if (!kaiBonuses.empty()) {
        CHECK(kaiBonuses[0].participants == 2);
        CHECK(kaiBonuses[0].bonusCredits == 250);
        CHECK(kaiBonuses[0].bonusXp == 100);
    }

    // The bounty for the gate, once, and the cores are gone.
    CHECK(srv.store().getOrCreateWallet(ada.localPlayerId()).cores == 0);
    CHECK(srv.store().getOrCreateWallet(ada.localPlayerId()).credits == 1000 + 250 + kRelayReigniteBaseCredits + kRelayReigniteFirstBonusCredits);

    // 2) Visitor Outpost LandingPad Refuel + Tip + Cooldown.
    const PlanetKey hub = srv.hubPlanet();
    ps.zone = ZoneKey{hub.galaxy, true, hub.star, hub.planet};
    kai.sendPlayerState(ps);
    const server::PlanetGeometry geom = srv.store().resolvePlanet(hub);
    CHECK(geom.valid && geom.landable);
    // Pick an anchor direction opposite the gate site so it is well outside the protected plaza.
    const dvec3 anchorDir = geom.hasGateSite ? normalize(dvec3{-geom.gateSiteDir.x, -geom.gateSiteDir.y, -geom.gateSiteDir.z})
                                             : dvec3{0, 1, 0};

    (void)ada.drainActionResults();
    const uint32_t claimReq = ada.claimParcel(hub, "Ada Station", anchorDir, 0.0, 120.0f);
    CHECK(claimReq != 0);
    pump(srv, {&ada, &kai}, 20);
    ParcelId parcelId = 0;
    for (const ActionResultMsg& r : ada.drainActionResults()) {
        if (r.requestId == claimReq && r.error == ActionError::Ok) parcelId = r.createdId;
    }
    CHECK(parcelId != 0);

    // Before placing a LandingPad, visitor refuel must NOT tip the owner.
    CHECK(kai.sendVisitorRefuel(hub, parcelId, ada.localPlayerId()));
    pump(srv, {&ada, &kai}, 15);
    CHECK(ada.drainVisitorTips().empty());

    // Place a LandingPad on Ada's parcel.
    StructureRecord pad;
    pad.parcelId = parcelId;
    pad.prefabId = build::kPrefabLandingPad;
    pad.scale = 1.0f;
    pad.ownerId = ada.localPlayerId();
    const uint32_t placeReq = ada.placeStructure(hub, pad);
    CHECK(placeReq != 0);
    pump(srv, {&ada, &kai}, 20);
    bool padPlaced = false;
    for (const ActionResultMsg& r : ada.drainActionResults()) {
        if (r.requestId == placeReq && r.error == ActionError::Ok) padPlaced = true;
    }
    CHECK(padPlaced);

    // Self-refuel must NOT tip the owner.
    CHECK(ada.sendVisitorRefuel(hub, parcelId, ada.localPlayerId()));
    pump(srv, {&ada, &kai}, 15);
    CHECK(ada.drainVisitorTips().empty());

    // Kai refuels at Ada's LandingPad -> Ada receives +25 cr tip!
    CHECK(kai.sendVisitorRefuel(hub, parcelId, ada.localPlayerId()));
    pump(srv, {&ada, &kai}, 20);
    const std::vector<VisitorTipMsg> tips = ada.drainVisitorTips();
    CHECK(tips.size() == 1);
    if (!tips.empty()) {
        CHECK(tips[0].planet == hub);
        CHECK(tips[0].parcelId == parcelId);
        CHECK(tips[0].visitorName == "Kai");
        CHECK(tips[0].tipCredits == 25);
    }

    // Immediate second refuel from Kai is blocked by per-visitor cooldown.
    CHECK(kai.sendVisitorRefuel(hub, parcelId, ada.localPlayerId()));
    pump(srv, {&ada, &kai}, 15);
    CHECK(ada.drainVisitorTips().empty());

    ada.disconnect();
    kai.disconnect();
    srv.stop();
}

}  // namespace

int main() {
    testProtocolRoundTrips();
    testCoopBonusCalculation();
    testVisitorPadEligibility();
    testServerCoopRelayAndVisitorRefuel();
    if (failures == 0) {
        std::printf("PASS test_mp_coop\n");
        return 0;
    }
    std::printf("FAIL test_mp_coop (%d failures)\n", failures);
    return 1;
}
