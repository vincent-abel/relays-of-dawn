// Unit & integration tests for Protocol v12: Squads / Explorer Guilds, squad tags in chat &
// online roster, /squad chat commands, and ParcelAccessPolicy::Squad build permission enforcement.
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "build/outpost_ops.h"
#include "game/net_session.h"
#include "net/client.h"
#include "net/protocol.h"
#include "server/server.h"
#include "server/world_store.h"
#include "world/types.h"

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

struct StubHost final : NetHost {
    std::vector<std::string> notices;
    void notify(const std::string& text) override { notices.push_back(text); }
    void learn(const PlanetKey&) override {}
    void gateEvent(const net::GateEventMsg&) override {}
    void planetSnapshot(const net::PlanetSnapshotMsg&) override {}
    void planetDeltas(const std::vector<net::DeltaBroadcastMsg>&) override {}
    void worldBegins() override {}
    void gateChanged(const GateRecord&) override {}
    void resourceTaken(const TakenRecord&) override {}
    void coreAnswered(const PlanetKey&, bool, const std::string&) override {}
    void takeRefused(const PlanetKey&, uint32_t, const std::string&) override {}
    void namePlanet(const DiscoveryRecord&) override {}
    void claimParcel(const std::string&) override {}
    void marketSnapshot(const net::MarketSnapshotMsg&) override {}
    void marketUpdate(const net::MarketUpdateMsg&) override {}
    void marketTradeAnswered(const PlanetKey&, Commodity, int, bool, bool, int64_t, const std::string&) override {}
    void coopBeacon(const net::CoopBeaconMsg&) override {}
    void relayCoopBonus(const net::RelayCoopBonusMsg&) override {}
    void visitorTip(const net::VisitorTipMsg&) override {}
    void outpostYieldResult(const net::OutpostYieldResultMsg&) override {}
    void communityEventSync(const net::CommunityEventSyncMsg&) override {}
    void accountAnswered(const net::AccountActionMsg&, bool, const std::string&) override {}
    void walletSync(const net::WalletSyncMsg&) override {}
};

void typeAndSend(NetSession& session, const NetSituation& at, const std::string& line) {
    session.openChat();
    for (char c : line) session.type(uint32_t(uint8_t(c)));
    session.sendChat(at);
}

void testProtocolV12() {
    CHECK(kProtoVersion >= 12);
    CHECK(uint16_t(MsgType::SquadAction) == 92);
    CHECK(uint16_t(MsgType::SquadUpdate) == 93);
    CHECK(uint8_t(ParcelAccessPolicy::Squad) == 3);
    CHECK(kParcelAccessPolicyCount == 4);
    CHECK(isValidParcelAccessPolicy(uint8_t(ParcelAccessPolicy::Squad)));
    CHECK(!isValidParcelAccessPolicy(4));

    // Shift+P cycle order: Private -> Visitors -> Squad -> Open Build -> Private.
    CHECK(nextParcelAccessPolicy(ParcelAccessPolicy::Private) == ParcelAccessPolicy::Visitors);
    CHECK(nextParcelAccessPolicy(ParcelAccessPolicy::Visitors) == ParcelAccessPolicy::Squad);
    CHECK(nextParcelAccessPolicy(ParcelAccessPolicy::Squad) == ParcelAccessPolicy::OpenBuild);
    CHECK(nextParcelAccessPolicy(ParcelAccessPolicy::OpenBuild) == ParcelAccessPolicy::Private);
    CHECK(std::string(parcelAccessPolicyName(ParcelAccessPolicy::Squad)) == "Squad");

    // Squad tag normalization & validation.
    CHECK(normalizeSquadTag("dawn") == "DAWN");
    CHECK(normalizeSquadTag("  rx9  ") == "RX9");
    CHECK(normalizeSquadTag("ABCDE") == "ABCDE");
    CHECK(normalizeSquadTag("ABCDEF").empty());
    CHECK(normalizeSquadTag("").empty());
    CHECK(normalizeSquadTag("A-B").empty());
    CHECK(isValidSquadTag("DAWN"));
    CHECK(!isValidSquadTag("dawn"));

    // SquadAction round-trip & invalid op rejection.
    {
        SquadActionMsg in{101, uint8_t(SquadOp::Create), "DAWN", "Relays Vanguard"};
        const std::vector<uint8_t> payload = encodeSquadAction(in);
        const std::vector<uint8_t> frame = encodeFrame(MsgType::SquadAction, payload);
        MsgType decodedType = MsgType::Hello;
        std::vector<uint8_t> decodedPayload;
        size_t consumed = 0;
        CHECK(tryDecodeFrame(frame.data(), frame.size(), decodedType, decodedPayload, consumed) == FrameStatus::Ok);
        CHECK(decodedType == MsgType::SquadAction);
        CHECK(consumed == frame.size());

        SquadActionMsg out;
        CHECK(decodeSquadAction(decodedPayload.data(), decodedPayload.size(), out));
        CHECK(out.requestId == 101);
        CHECK(out.op == uint8_t(SquadOp::Create));
        CHECK(out.tag == "DAWN");
        CHECK(out.name == "Relays Vanguard");

        SquadActionMsg bad;
        CHECK(!decodeSquadAction(decodedPayload.data(), decodedPayload.size() - 1, bad));

        SquadActionMsg badOp = in;
        badOp.op = 9;
        const std::vector<uint8_t> badOpBuf = encodeSquadAction(badOp);
        CHECK(!decodeSquadAction(badOpBuf.data(), badOpBuf.size(), bad));
    }

    // SquadUpdate round-trip.
    {
        SquadUpdateMsg in{101, true, 77, "DAWN", "Relays Vanguard", {"Alice", "Bob"}, "Created squad [DAWN]"};
        const std::vector<uint8_t> payload = encodeSquadUpdate(in);
        const std::vector<uint8_t> frame = encodeFrame(MsgType::SquadUpdate, payload);
        MsgType decodedType = MsgType::Hello;
        std::vector<uint8_t> decodedPayload;
        size_t consumed = 0;
        CHECK(tryDecodeFrame(frame.data(), frame.size(), decodedType, decodedPayload, consumed) == FrameStatus::Ok);
        CHECK(decodedType == MsgType::SquadUpdate);
        CHECK(consumed == frame.size());

        SquadUpdateMsg out;
        CHECK(decodeSquadUpdate(decodedPayload.data(), decodedPayload.size(), out));
        CHECK(out.requestId == 101);
        CHECK(out.ok);
        CHECK(out.squadId == 77);
        CHECK(out.tag == "DAWN");
        CHECK(out.name == "Relays Vanguard");
        CHECK(out.members == (std::vector<std::string>{"Alice", "Bob"}));
        CHECK(out.message == "Created squad [DAWN]");

        SquadUpdateMsg bad;
        CHECK(!decodeSquadUpdate(decodedPayload.data(), decodedPayload.size() - 2, bad));
    }

    // ChatMessage::squadTag & OnlinePlayerEntry::squadTag round-trips.
    {
        ChatMessage chat;
        chat.senderId = 5;
        chat.senderName = "Alice";
        chat.senderRank = 2;
        chat.global = true;
        chat.text = "Meet at hub!";
        chat.timestampMs = 123456;
        chat.squadTag = "DAWN";
        const std::vector<uint8_t> buf = encodeChatRecv(chat);
        ChatMessage out;
        CHECK(decodeChatRecv(buf.data(), buf.size(), out));
        CHECK(out.squadTag == "DAWN");
        CHECK(out.senderName == "Alice");
    }
    {
        OnlineRosterResponseMsg roster;
        OnlinePlayerEntry e;
        e.playerId = 5;
        e.playerName = "Alice";
        e.explorerRank = 3;
        e.onFoot = true;
        e.squadTag = "DAWN";
        roster.players.push_back(e);
        const std::vector<uint8_t> buf = encodeOnlineRosterResponse(roster);
        OnlineRosterResponseMsg out;
        CHECK(decodeOnlineRosterResponse(buf.data(), buf.size(), out));
        CHECK(out.players.size() == 1);
        CHECK(out.players[0].squadTag == "DAWN");
    }
}

void testWorldStoreSquadsAndPermissions() {
    server::WorldStore store;
    std::string err;
    CHECK(store.open(":memory:", kOfficialSeed, err));

    const PlanetKey hub = store.hub();
    const server::PlanetGeometry geom = store.resolvePlanet(hub);
    const dvec3 anchorDir = normalize(dvec3{-geom.gateSiteDir.x, -geom.gateSiteDir.y, -geom.gateSiteDir.z});

    // Squad create / duplicate-tag rejection / join / leave.
    server::SquadInfo sq;
    std::string msg;
    CHECK(store.createSquad(10, "Alice", "bad-tag", "Bad", 1000, sq, msg) == ActionError::InvalidArgument);
    CHECK(store.createSquad(10, "Alice", "TOOLONG", "Bad", 1000, sq, msg) == ActionError::InvalidArgument);
    CHECK(store.createSquad(10, "Alice", "dawn", "Dawn Vanguard", 1000, sq, msg) == ActionError::Ok);
    CHECK(sq.id != 0);
    CHECK(sq.tag == "DAWN");
    CHECK(sq.name == "Dawn Vanguard");
    CHECK(sq.leaderId == 10);
    CHECK(sq.members == (std::vector<std::string>{"Alice"}));

    // Duplicate tag rejected (case-insensitive via normalization).
    server::SquadInfo dup;
    CHECK(store.createSquad(20, "Bob", "DAWN", "Copycats", 1001, dup, msg) == ActionError::AlreadyExists);
    // Already-in-squad rejected.
    CHECK(store.createSquad(10, "Alice", "NOVA", "Second Squad", 1002, dup, msg) == ActionError::AlreadyExists);

    // Bob joins DAWN; Carol stays solo.
    CHECK(store.joinSquad(20, "Bob", "NOPE", sq, msg) == ActionError::NotFound);
    CHECK(store.joinSquad(20, "Bob", "dawn", sq, msg) == ActionError::Ok);
    CHECK(sq.tag == "DAWN");
    CHECK(sq.members == (std::vector<std::string>{"Alice", "Bob"}));
    CHECK(store.areSameSquad(10, 20));
    CHECK(!store.areSameSquad(10, 30));
    CHECK(!store.areSameSquad(30, 30));

    // Alice claims a parcel and places a LandingPad, then sets policy to Squad.
    ParcelRecord parcel;
    CHECK(store.claimParcel(hub, 10, "Alice", "Squad Outpost", anchorDir, 0.0, 128.0f,
                            kParcelPublicVisit, 2000, parcel, msg) == ActionError::Ok);
    StructureRecord pad;
    pad.parcelId = parcel.id;
    pad.prefabId = build::kPrefabLandingPad;
    pad.x = -8.0f;
    StructureRecord padOut;
    CHECK(store.placeStructure(hub, 10, pad, padOut, msg) == ActionError::Ok);

    CHECK(store.setParcelPolicy(hub, 10, parcel.id, uint8_t(ParcelAccessPolicy::Squad), msg) == ActionError::Ok);

    // Visitors (even Carol, non-squadmate) can still refuel on Squad policy.
    CHECK(store.validateVisitorRefuel(hub, parcel.id, 10, msg) == ActionError::Ok);
    parcel.accessPolicy = uint8_t(ParcelAccessPolicy::Squad);
    const build::OutpostCapabilities withPad = build::capabilitiesFromCounts(1, 0, 0, 1, 0);
    CHECK(build::canVisitorLandingPadRefuel(parcel, withPad, 30, true, 20.0, 100.0, 20.0, 0.0));

    // Squadmate Bob can place & remove structures on Alice's Squad parcel.
    StructureRecord bobReq;
    bobReq.parcelId = parcel.id;
    bobReq.prefabId = 0;
    bobReq.x = 6.0f;
    bobReq.z = 4.0f;
    StructureRecord bobOut;
    CHECK(store.placeStructure(hub, 20, bobReq, bobOut, msg) == ActionError::Ok);
    CHECK(bobOut.ownerId == 20);

    // Non-squadmate Carol is denied placing or removing structures.
    StructureRecord carolOut;
    CHECK(store.placeStructure(hub, 30, bobReq, carolOut, msg) == ActionError::PermissionDenied);
    ParcelId removedParcel = 0;
    CHECK(store.removeStructure(hub, 30, bobOut.id, removedParcel, msg) == ActionError::PermissionDenied);

    // Squadmate Bob can remove structures (even Alice's or his own) on the Squad parcel.
    CHECK(store.removeStructure(hub, 20, bobOut.id, removedParcel, msg) == ActionError::Ok);
    CHECK(removedParcel == parcel.id);

    // Bob leaves the squad -> build permission immediately revoked.
    CHECK(store.leaveSquad(20, msg) == ActionError::Ok);
    CHECK(!store.areSameSquad(10, 20));
    CHECK(store.placeStructure(hub, 20, bobReq, bobOut, msg) == ActionError::PermissionDenied);

    // Alice leaves -> squad has 0 members and is deleted, freeing tag DAWN.
    CHECK(store.leaveSquad(10, msg) == ActionError::Ok);
    CHECK(store.leaveSquad(10, msg) == ActionError::NotFound);
    CHECK(!store.getPlayerSquad(10, sq));
    CHECK(store.createSquad(30, "Carol", "DAWN", "Reborn Dawn", 3000, sq, msg) == ActionError::Ok);
    CHECK(sq.tag == "DAWN");
    CHECK(sq.leaderId == 30);
}

void testLiveServerSquadFlow() {
    server::GameServer srv;
    server::ServerConfig cfg;
    cfg.bindHost = "127.0.0.1";
    cfg.port = 0;
    cfg.seed = kOfficialSeed;
    cfg.dbPath = ":memory:";

    std::string err;
    CHECK(srv.start(cfg, err));
    const uint16_t port = srv.localPort();
    const PlanetKey hub = srv.hubPlanet();

    // Use NetSession for Alice to exercise /squad chat commands end-to-end, and NetClient for Bob & Carol.
    StubHost aliceHost;
    NetSession aliceSession(aliceHost);
    CHECK(aliceSession.connect("127.0.0.1", port, "Alice", 1));

    NetClient bob, carol;
    CHECK(bob.connect("127.0.0.1", port, "Bob", 0, err, 0));
    CHECK(carol.connect("127.0.0.1", port, "Carol", 0, err, 0));

    NetSituation aliceAt;
    aliceAt.seed = kOfficialSeed;
    aliceAt.zone = {hub.galaxy, true, hub.star, hub.planet};
    aliceAt.playerName = "Alice";
    aliceAt.self.zone = aliceAt.zone;

    auto pumpAll = [&](int rounds = 25) {
        for (int i = 0; i < rounds; ++i) {
            srv.step(5);
            aliceSession.update(0.016, aliceAt);
            bob.poll(0.016);
            carol.poll(0.016);
        }
    };

    pumpAll(30);
    CHECK(aliceSession.online());
    CHECK(bob.state() == ConnectionState::Connected);
    CHECK(carol.state() == ConnectionState::Connected);

    // Alice creates squad [DAWN] via /squad chat command.
    typeAndSend(aliceSession, aliceAt, "/squad create dawn Dawn Explorers");
    pumpAll(25);
    CHECK(aliceSession.squadTag() == "DAWN");
    CHECK(aliceSession.squadName() == "Dawn Explorers");

    // Bob joins [DAWN] via NetClient::sendSquadAction.
    const uint32_t joinReq = bob.sendSquadAction(SquadOp::Join, "DAWN");
    CHECK(joinReq != 0);
    pumpAll(25);
    auto bobUpdates = bob.drainSquadUpdates();
    CHECK(bobUpdates.size() == 1);
    if (!bobUpdates.empty()) {
        CHECK(bobUpdates[0].requestId == joinReq);
        CHECK(bobUpdates[0].ok);
        CHECK(bobUpdates[0].tag == "DAWN");
        CHECK(bobUpdates[0].members.size() == 2);
    }

    // Alice sends global chat -> Bob receives ChatMessage with squadTag == "DAWN".
    typeAndSend(aliceSession, aliceAt, "/g Rally at squad base!");
    pumpAll(20);
    auto bobChat = bob.drainChat();
    bool sawSquadChat = false;
    for (const ChatMessage& m : bobChat) {
        if (m.senderName == "Alice" && m.squadTag == "DAWN" && m.text == "Rally at squad base!") {
            sawSquadChat = true;
        }
    }
    CHECK(sawSquadChat);

    // Online roster carries [DAWN] for Alice and Bob, empty for Carol.
    CHECK(carol.requestOnlineRoster(32));
    pumpAll(20);
    auto rosters = carol.drainOnlineRoster();
    CHECK(!rosters.empty());
    if (!rosters.empty()) {
        std::string aliceTag = "UNSET", bobTag = "UNSET", carolTag = "UNSET";
        for (const OnlinePlayerEntry& e : rosters.back().players) {
            if (e.playerName == "Alice") aliceTag = e.squadTag;
            else if (e.playerName == "Bob") bobTag = e.squadTag;
            else if (e.playerName == "Carol") carolTag = e.squadTag;
        }
        CHECK(aliceTag == "DAWN");
        CHECK(bobTag == "DAWN");
        CHECK(carolTag.empty());
    }

    // Alice claims a parcel and sets policy to Squad: Bob can build, Carol cannot.
    const server::PlanetGeometry geom = srv.store().resolvePlanet(hub);
    const dvec3 anchorDir = normalize(dvec3{-geom.gateSiteDir.x, -geom.gateSiteDir.y, -geom.gateSiteDir.z});
    CHECK(bob.subscribePlanet(hub));
    CHECK(carol.subscribePlanet(hub));
    pumpAll(15);
    (void)bob.drainSnapshots();
    (void)carol.drainSnapshots();

    aliceSession.claimParcel(hub, "DAWN HQ", anchorDir, 0.0, 128.0f, kParcelPublicVisit, 0);
    pumpAll(25);
    auto bobDeltas = bob.drainDeltas();
    ParcelId parcelId = 0;
    for (const auto& d : bobDeltas) {
        if (d.kind == DeltaKind::ParcelAdded) parcelId = d.parcel.id;
    }
    CHECK(parcelId != 0);

    aliceSession.setParcelPolicy(hub, parcelId, uint8_t(ParcelAccessPolicy::Squad));
    pumpAll(25);
    (void)bob.drainDeltas();
    (void)carol.drainDeltas();

    StructureRecord s;
    s.parcelId = parcelId;
    s.prefabId = 0;
    s.x = 5.0f;
    CHECK(bob.placeStructure(hub, s) != 0);
    CHECK(carol.placeStructure(hub, s) != 0);
    pumpAll(25);

    auto bobRes = bob.drainActionResults();
    auto carolRes = carol.drainActionResults();
    CHECK(!bobRes.empty() && bobRes.back().error == ActionError::Ok);
    CHECK(!carolRes.empty() && carolRes.back().error == ActionError::PermissionDenied);

    // Alice queries /squad info and leaves via /squad leave.
    typeAndSend(aliceSession, aliceAt, "/squad");
    pumpAll(20);
    CHECK(aliceSession.squadTag() == "DAWN");
    CHECK(aliceSession.squadMembers().size() == 2);

    typeAndSend(aliceSession, aliceAt, "/squad leave");
    pumpAll(20);
    CHECK(aliceSession.squadTag().empty());

    aliceSession.close();
    bob.disconnect();
    carol.disconnect();
    srv.stop();
}

}  // namespace

int main() {
    testProtocolV12();
    testWorldStoreSquadsAndPermissions();
    testLiveServerSquadFlow();
    if (failures > 0) {
        std::printf("test_squads: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("test_squads: all checks passed\n");
    return 0;
}
