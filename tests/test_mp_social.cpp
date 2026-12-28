// Unit and loopback integration tests for Multiplayer Protocol v9:
// Explorer Rank sync, Co-op Waypoint Beacons, and Online Players Roster.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "core/paths.h"
#include "net/client.h"
#include "net/protocol.h"
#include "server/server.h"
#include "world/reputation.h"

using namespace wx;
using namespace wx::net;
using namespace wx::server;

namespace {

int gFailures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++gFailures;                                                         \
        }                                                                        \
    } while (0)

PlanetKey makePlanet(int64_t gx, uint32_t starIdx, int32_t planetIdx) {
    PlanetKey pk;
    pk.galaxy = {gx, 0, 0};
    pk.star = {{1, 2, 3, 4}, starIdx};
    pk.planet = planetIdx;
    return pk;
}

ZoneKey makeZone(const PlanetKey& pk, bool inSystem = true) {
    ZoneKey z;
    z.galaxy = pk.galaxy;
    z.inSystem = inSystem;
    z.star = pk.star;
    z.planet = pk.planet;
    return z;
}

void testProtocolV9Codecs() {
    CHECK(kProtoVersion >= 9);
    CHECK(uint16_t(MsgType::CoopBeacon) == 80);
    CHECK(uint16_t(MsgType::OnlineRosterRequest) == 81);
    CHECK(uint16_t(MsgType::OnlineRosterResponse) == 82);

    // 1. HelloMsg with explorerRank
    {
        HelloMsg in;
        in.version = kProtoVersion;
        in.playerName = "Aria";
        in.avatarVariant = 2;
        in.explorerRank = 4;
        const auto bytes = encodeHello(in);
        HelloMsg out;
        CHECK(decodeHello(bytes.data(), bytes.size(), out));
        CHECK(out.version == kProtoVersion);
        CHECK(out.playerName == "Aria");
        CHECK(out.avatarVariant == 2);
        CHECK(out.explorerRank == 4);
        CHECK(!decodeHello(bytes.data(), bytes.size() - 1, out));
    }

    // 2. RemotePlayerState (PlayerState) with explorerRank
    {
        RemotePlayerState in;
        in.id = 42;
        std::snprintf(in.name, sizeof(in.name), "%s", "Kael");
        in.zone = makeZone(makePlanet(1, 7, 2));
        in.onFoot = true;
        in.posKm = {12.5, -3.25, 8.75};
        in.rot = Quat{1, 0, 0, 0};
        in.velKmS = {0.01, 0.0, -0.02};
        in.explorerRank = 5;
        in.serverTimeMs = 123456;
        const auto bytes = encodePlayerState(in);
        RemotePlayerState out;
        CHECK(decodePlayerState(bytes.data(), bytes.size(), out));
        CHECK(out.id == 42);
        CHECK(std::string(out.name) == "Kael");
        CHECK(out.zone == in.zone);
        CHECK(out.onFoot == true);
        CHECK(out.explorerRank == 5);
        CHECK(out.serverTimeMs == 123456);
    }

    // 3. ChatMessage with senderRank
    {
        ChatMessage in;
        in.senderId = 9;
        in.senderName = "Nova";
        in.senderRank = 3;
        in.global = true;
        in.zone = makeZone(makePlanet(0, 1, 0));
        in.text = "Relay lit in Vega!";
        in.timestampMs = 9999;
        const auto bytes = encodeChatRecv(in);
        ChatMessage out;
        CHECK(decodeChatRecv(bytes.data(), bytes.size(), out));
        CHECK(out.senderId == 9);
        CHECK(out.senderName == "Nova");
        CHECK(out.senderRank == 3);
        CHECK(out.global == true);
        CHECK(out.text == "Relay lit in Vega!");
        CHECK(out.timestampMs == 9999);
    }

    // 4. CoopBeaconMsg round-trip and validation
    for (uint8_t kind = 0; kind < kCoopBeaconKindCount; ++kind) {
        CoopBeaconMsg in;
        in.senderId = 100 + kind;
        in.senderName = "PathfinderOne";
        in.senderRank = 2;
        in.kind = kind;
        in.planet = makePlanet(2, 11, 3);
        in.zone = makeZone(in.planet);
        in.posLocal = {100.5, -20.25, 44.0};
        in.label = "Dormant Relay - Kepler IV";
        in.ttlSeconds = 180;

        const auto bytes = encodeCoopBeacon(in);
        CoopBeaconMsg out;
        CHECK(decodeCoopBeacon(bytes.data(), bytes.size(), out));
        CHECK(out.senderId == in.senderId);
        CHECK(out.senderName == in.senderName);
        CHECK(out.senderRank == in.senderRank);
        CHECK(out.kind == kind);
        CHECK(out.zone == in.zone);
        CHECK(out.planet == in.planet);
        CHECK(std::fabs(out.posLocal.x - in.posLocal.x) < 1e-9);
        CHECK(std::fabs(out.posLocal.y - in.posLocal.y) < 1e-9);
        CHECK(std::fabs(out.posLocal.z - in.posLocal.z) < 1e-9);
        CHECK(out.label == in.label);
        CHECK(out.ttlSeconds == 180);
        CHECK(!decodeCoopBeacon(bytes.data(), bytes.size() - 1, out));
    }
    {
        CoopBeaconMsg bad;
        bad.kind = kCoopBeaconKindCount;  // invalid kind
        const auto bytes = encodeCoopBeacon(bad);
        CoopBeaconMsg out;
        CHECK(!decodeCoopBeacon(bytes.data(), bytes.size(), out));
    }

    // 5. OnlineRosterRequest / OnlineRosterResponse round-trip
    {
        OnlineRosterRequestMsg req{32}, reqOut{0};
        const auto reqBytes = encodeOnlineRosterRequest(req);
        CHECK(decodeOnlineRosterRequest(reqBytes.data(), reqBytes.size(), reqOut));
        CHECK(reqOut.maxEntries == 32);

        OnlineRosterResponseMsg resp;
        OnlinePlayerEntry e1;
        e1.playerId = 1;
        e1.playerName = "Alice";
        e1.explorerRank = 4;
        e1.planet = makePlanet(0, 10, 1);
        e1.zone = makeZone(e1.planet);
        e1.onFoot = true;

        OnlinePlayerEntry e2;
        e2.playerId = 2;
        e2.playerName = "Bob";
        e2.explorerRank = 1;
        e2.planet = makePlanet(0, 0, -1);
        e2.zone = makeZone(e2.planet, false);
        e2.onFoot = false;

        resp.players = {e1, e2};
        const auto respBytes = encodeOnlineRosterResponse(resp);
        OnlineRosterResponseMsg respOut;
        CHECK(decodeOnlineRosterResponse(respBytes.data(), respBytes.size(), respOut));
        CHECK(respOut.players.size() == 2);
        CHECK(respOut.players[0].playerId == 1);
        CHECK(respOut.players[0].playerName == "Alice");
        CHECK(respOut.players[0].explorerRank == 4);
        CHECK(respOut.players[0].zone == e1.zone);
        CHECK(respOut.players[0].planet == e1.planet);
        CHECK(respOut.players[0].onFoot == true);
        CHECK(respOut.players[1].playerId == 2);
        CHECK(respOut.players[1].playerName == "Bob");
        CHECK(respOut.players[1].explorerRank == 1);
        CHECK(respOut.players[1].zone == e2.zone);
        CHECK(respOut.players[1].onFoot == false);
        CHECK(!decodeOnlineRosterResponse(respBytes.data(), respBytes.size() - 1, respOut));
    }
}

void testLoopbackRankRosterAndBeacons() {
    const std::filesystem::path dbPath = std::filesystem::temp_directory_path() / "wx_test_mp_social.db";
    std::error_code ec;
    std::filesystem::remove(dbPath, ec);

    GameServer server;
    ServerConfig cfg;
    cfg.bindHost = "127.0.0.1";
    cfg.port = 0;
    cfg.dbPath = wx::utf8Path(dbPath);
    std::string err;
    CHECK(server.start(cfg, err));
    const uint16_t port = server.localPort();
    CHECK(port != 0);

    NetClient alice, bob;
    CHECK(alice.connect("127.0.0.1", port, "Alice", 0, err, 4));  // Relay Warden
    CHECK(bob.connect("127.0.0.1", port, "Bob", 1, err, 2));      // Pathfinder

    auto pump = [&](auto&& cond, int maxIters = 300) {
        for (int i = 0; i < maxIters && !cond(); ++i) {
            server.step(5);
            alice.poll(0.01);
            bob.poll(0.01);
        }
        return cond();
    };

    CHECK(pump([&] {
        return alice.state() == ConnectionState::Connected && bob.state() == ConnectionState::Connected;
    }));

    // Put both Alice and Bob into the same system first so the server indexes both peers in that zone.
    const PlanetKey pk = makePlanet(0, 5, 2);
    const ZoneKey zone = makeZone(pk, true);

    RemotePlayerState sa;
    sa.zone = zone;
    sa.onFoot = true;
    sa.posKm = {1.0, 2.0, 3.0};
    sa.explorerRank = 5;  // Dawn Architect

    RemotePlayerState sb;
    sb.zone = zone;
    sb.onFoot = false;
    sb.posKm = {4.0, 5.0, 6.0};
    sb.explorerRank = 2;  // Pathfinder

    CHECK(alice.sendPlayerState(sa));
    CHECK(bob.sendPlayerState(sb));
    CHECK(pump([&] { return server.zonePeerCount(zone) == 2; }));

    // Re-send Alice's state now that Bob is indexed in the same system, and verify Bob receives explorerRank == 5.
    sa.posKm = {1.5, 2.0, 3.0};
    CHECK(alice.sendPlayerState(sa));

    std::vector<RemotePlayerState> bobSeen;
    CHECK(pump([&] {
        bobSeen = bob.remotePlayers();
        return !bobSeen.empty();
    }));
    CHECK(bobSeen.size() == 1);
    if (!bobSeen.empty()) {
        CHECK(std::string(bobSeen[0].name) == "Alice");
        CHECK(bobSeen[0].explorerRank == 5);
        CHECK(bobSeen[0].onFoot == true);
    }

    // Verify ChatMessage carries authoritative senderRank.
    CHECK(alice.sendChat(true, zone, "Meet at the relay"));
    std::vector<ChatMessage> bobChat;
    CHECK(pump([&] {
        auto drained = bob.drainChat();
        bobChat.insert(bobChat.end(), drained.begin(), drained.end());
        return !bobChat.empty();
    }));
    if (!bobChat.empty()) {
        CHECK(bobChat[0].senderName == "Alice");
        CHECK(bobChat[0].senderRank == 5);
        CHECK(bobChat[0].text == "Meet at the relay");
    }

    // Verify OnlineRosterRequest / OnlineRosterResponse lists both connected pilots accurately.
    CHECK(bob.requestOnlineRoster(64));
    std::vector<OnlineRosterResponseMsg> rosters;
    CHECK(pump([&] {
        auto drained = bob.drainOnlineRoster();
        rosters.insert(rosters.end(), drained.begin(), drained.end());
        return !rosters.empty();
    }));
    if (!rosters.empty()) {
        CHECK(rosters.back().players.size() == 2);
        if (rosters.back().players.size() == 2) {
            // Sorted by rank desc: Alice (5) first, Bob (2) second.
            CHECK(rosters.back().players[0].playerName == "Alice");
            CHECK(rosters.back().players[0].explorerRank == 5);
            CHECK(rosters.back().players[0].onFoot == true);
            CHECK(rosters.back().players[0].planet == pk);
            CHECK(rosters.back().players[1].playerName == "Bob");
            CHECK(rosters.back().players[1].explorerRank == 2);
            CHECK(rosters.back().players[1].onFoot == false);
            CHECK(rosters.back().players[1].planet == pk);
        }
    }

    // Verify CoopBeacon relay with authoritative sender stamping + rate limiting.
    CoopBeaconMsg beacon;
    beacon.senderId = 99999;          // spoofed, server must overwrite
    beacon.senderName = "Impostor";   // spoofed, server must overwrite
    beacon.senderRank = 0;            // spoofed, server must overwrite
    beacon.kind = uint8_t(CoopBeaconKind::DormantRelay);
    beacon.zone = zone;
    beacon.planet = pk;
    beacon.posLocal = {10.0, 20.0, 30.0};
    beacon.label = "Dormant Gate Alpha";
    beacon.ttlSeconds = 120;
    CHECK(alice.sendCoopBeacon(beacon));

    // Immediate second beacon from Alice should be rate-limited (5s window).
    CoopBeaconMsg spam = beacon;
    spam.label = "Spam Beacon";
    CHECK(alice.sendCoopBeacon(spam));

    // Bob's first beacon should still go through immediately.
    CoopBeaconMsg bobBeacon;
    bobBeacon.kind = uint8_t(CoopBeaconKind::Rally);
    bobBeacon.zone = zone;
    bobBeacon.planet = pk;
    bobBeacon.posLocal = {5.0, 6.0, 7.0};
    bobBeacon.label = "Bob Rally";
    bobBeacon.ttlSeconds = 90;
    CHECK(bob.sendCoopBeacon(bobBeacon));

    std::vector<CoopBeaconMsg> bobBeacons;
    CHECK(pump([&] {
        auto drained = bob.drainCoopBeacons();
        bobBeacons.insert(bobBeacons.end(), drained.begin(), drained.end());
        return bobBeacons.size() >= 2;
    }));
    // Pump a bit more to confirm Alice's spam beacon was NOT relayed.
    for (int i = 0; i < 20; ++i) {
        server.step(5);
        bob.poll(0.01);
        auto drained = bob.drainCoopBeacons();
        bobBeacons.insert(bobBeacons.end(), drained.begin(), drained.end());
    }
    CHECK(bobBeacons.size() == 2);
    if (bobBeacons.size() >= 2) {
        CHECK(bobBeacons[0].senderId == alice.localPlayerId());
        CHECK(bobBeacons[0].senderName == "Alice");
        CHECK(bobBeacons[0].senderRank == 5);
        CHECK(bobBeacons[0].kind == uint8_t(CoopBeaconKind::DormantRelay));
        CHECK(bobBeacons[0].label == "Dormant Gate Alpha");
        CHECK(bobBeacons[0].ttlSeconds == 120);

        CHECK(bobBeacons[1].senderId == bob.localPlayerId());
        CHECK(bobBeacons[1].senderName == "Bob");
        CHECK(bobBeacons[1].senderRank == 2);
        CHECK(bobBeacons[1].label == "Bob Rally");
    }

    alice.disconnect();
    bob.disconnect();
    server.stop();
    std::filesystem::remove(dbPath, ec);
    std::filesystem::remove(wx::fsPath(wx::utf8Path(dbPath) + ".key"), ec);
}

}  // namespace

int main() {
    testProtocolV9Codecs();
    testLoopbackRankRosterAndBeacons();
    if (gFailures != 0) {
        std::printf("test_mp_social FAILED with %d failure(s)\n", gFailures);
        return 1;
    }
    std::printf("test_mp_social OK\n");
    return 0;
}
