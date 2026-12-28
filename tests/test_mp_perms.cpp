// Unit & integration tests for Protocol v11: multiplayer parcel access policies
// (Private / Visitors / OpenBuild) and server-side authoritative outpost yield collection.
#include <sqlite3.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "core/paths.h"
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

void pump(server::GameServer& srv, std::vector<NetClient*> clients, int rounds = 20) {
    for (int i = 0; i < rounds; ++i) {
        srv.step(5);
        for (NetClient* c : clients) c->poll(0.016);
    }
}

void testProtocolV11() {
    CHECK(kProtoVersion >= 11);
    CHECK(uint16_t(MsgType::SetParcelPolicy) == 88);
    CHECK(uint16_t(MsgType::CollectOutpostYield) == 89);
    CHECK(uint16_t(MsgType::OutpostYieldResult) == 90);

    const PlanetKey pk{{0, 0, 0}, {{1, 398, 2, -1}, 4}, 2};

    // SetParcelPolicy round-trip + invalid policy rejection.
    {
        SetParcelPolicyMsg in{42, pk, 9001, uint8_t(ParcelAccessPolicy::OpenBuild)};
        const std::vector<uint8_t> payload = encodeSetParcelPolicy(in);
        const std::vector<uint8_t> frame = encodeFrame(MsgType::SetParcelPolicy, payload);
        MsgType decodedType = MsgType::Hello;
        std::vector<uint8_t> decodedPayload;
        size_t consumed = 0;
        CHECK(tryDecodeFrame(frame.data(), frame.size(), decodedType, decodedPayload, consumed) == FrameStatus::Ok);
        CHECK(decodedType == MsgType::SetParcelPolicy);
        CHECK(consumed == frame.size());

        SetParcelPolicyMsg out;
        CHECK(decodeSetParcelPolicy(decodedPayload.data(), decodedPayload.size(), out));
        CHECK(out.requestId == 42);
        CHECK(out.planet == pk);
        CHECK(out.parcelId == 9001);
        CHECK(out.accessPolicy == uint8_t(ParcelAccessPolicy::OpenBuild));

        SetParcelPolicyMsg bad;
        CHECK(!decodeSetParcelPolicy(decodedPayload.data(), decodedPayload.size() - 1, bad));

        SetParcelPolicyMsg invalidPol = in;
        invalidPol.accessPolicy = 99;
        const std::vector<uint8_t> badBuf = encodeSetParcelPolicy(invalidPol);
        CHECK(!decodeSetParcelPolicy(badBuf.data(), badBuf.size(), bad));
    }

    // CollectOutpostYield round-trip.
    {
        CollectOutpostYieldMsg in{77, pk, 1234};
        const std::vector<uint8_t> payload = encodeCollectOutpostYield(in);
        const std::vector<uint8_t> frame = encodeFrame(MsgType::CollectOutpostYield, payload);
        MsgType decodedType = MsgType::Hello;
        std::vector<uint8_t> decodedPayload;
        size_t consumed = 0;
        CHECK(tryDecodeFrame(frame.data(), frame.size(), decodedType, decodedPayload, consumed) == FrameStatus::Ok);
        CHECK(decodedType == MsgType::CollectOutpostYield);
        CHECK(consumed == frame.size());

        CollectOutpostYieldMsg out;
        CHECK(decodeCollectOutpostYield(decodedPayload.data(), decodedPayload.size(), out));
        CHECK(out.requestId == 77);
        CHECK(out.planet == pk);
        CHECK(out.parcelId == 1234);

        CollectOutpostYieldMsg bad;
        CHECK(!decodeCollectOutpostYield(decodedPayload.data(), decodedPayload.size() - 2, bad));
    }

    // OutpostYieldResult round-trip + negative value rejection.
    {
        OutpostYieldResultMsg in{77, true, 1234, 180, 5.5, ""};
        const std::vector<uint8_t> payload = encodeOutpostYieldResult(in);
        const std::vector<uint8_t> frame = encodeFrame(MsgType::OutpostYieldResult, payload);
        MsgType decodedType = MsgType::Hello;
        std::vector<uint8_t> decodedPayload;
        size_t consumed = 0;
        CHECK(tryDecodeFrame(frame.data(), frame.size(), decodedType, decodedPayload, consumed) == FrameStatus::Ok);
        CHECK(decodedType == MsgType::OutpostYieldResult);
        CHECK(consumed == frame.size());

        OutpostYieldResultMsg out;
        CHECK(decodeOutpostYieldResult(decodedPayload.data(), decodedPayload.size(), out));
        CHECK(out.requestId == 77);
        CHECK(out.ok);
        CHECK(out.parcelId == 1234);
        CHECK(out.creditsAwarded == 180);
        CHECK(std::fabs(out.materialsAwarded - 5.5) < 1e-9);
        CHECK(out.reason.empty());

        OutpostYieldResultMsg bad;
        CHECK(!decodeOutpostYieldResult(decodedPayload.data(), decodedPayload.size() - 1, bad));

        OutpostYieldResultMsg neg = in;
        neg.creditsAwarded = -5;
        const std::vector<uint8_t> negBuf = encodeOutpostYieldResult(neg);
        CHECK(!decodeOutpostYieldResult(negBuf.data(), negBuf.size(), bad));

        OutpostYieldResultMsg negMat = in;
        negMat.materialsAwarded = -0.5;
        const std::vector<uint8_t> negMatBuf = encodeOutpostYieldResult(negMat);
        CHECK(!decodeOutpostYieldResult(negMatBuf.data(), negMatBuf.size(), bad));
    }

    // ParcelRecord::accessPolicy inside PlanetSnapshot & DeltaBroadcast::ParcelPolicyUpdated.
    {
        ParcelRecord pr;
        pr.id = 55;
        pr.planet = pk;
        pr.ownerId = 7;
        pr.ownerName = "Ada";
        pr.title = "Dawn Base";
        pr.anchorDir = {0, 1, 0};
        pr.radiusM = 128.0f;
        pr.style = 1;
        pr.accessPolicy = uint8_t(ParcelAccessPolicy::Private);

        PlanetSnapshotMsg snap;
        snap.planet = pk;
        snap.parcels.push_back(pr);
        const std::vector<uint8_t> buf = encodePlanetSnapshot(snap);
        PlanetSnapshotMsg out;
        CHECK(decodePlanetSnapshot(buf.data(), buf.size(), out));
        CHECK(out.parcels.size() == 1);
        CHECK(out.parcels[0].accessPolicy == uint8_t(ParcelAccessPolicy::Private));

        DeltaBroadcastMsg delta;
        delta.planet = pk;
        delta.kind = DeltaKind::ParcelPolicyUpdated;
        delta.policyParcelId = 55;
        delta.parcelAccessPolicy = uint8_t(ParcelAccessPolicy::OpenBuild);
        const std::vector<uint8_t> dBuf = encodeDeltaBroadcast(delta);
        DeltaBroadcastMsg dOut;
        CHECK(decodeDeltaBroadcast(dBuf.data(), dBuf.size(), dOut));
        CHECK(dOut.kind == DeltaKind::ParcelPolicyUpdated);
        CHECK(dOut.policyParcelId == 55);
        CHECK(dOut.parcelAccessPolicy == uint8_t(ParcelAccessPolicy::OpenBuild));

        // applyPlanetDelta updates accessPolicy cleanly.
        std::optional<DiscoveryRecord> disc;
        std::vector<ParcelRecord> parcels = {pr};
        std::vector<StructureRecord> structs;
        CHECK(applyPlanetDelta(dOut, disc, parcels, structs));
        CHECK(parcels[0].accessPolicy == uint8_t(ParcelAccessPolicy::OpenBuild));
        CHECK(!applyPlanetDelta(dOut, disc, parcels, structs));  // no-op when unchanged
    }
}

void testWorldStorePolicyAndMigration() {
    const std::filesystem::path dbPath = std::filesystem::temp_directory_path() / "wx_test_mp_perms_migration.db";
    std::filesystem::remove(dbPath);

    const PlanetKey hub = server::WorldStore::findHubPlanet(kOfficialSeed);
    ParcelId legacyId = 0;

    // Create a legacy DB lacking access_policy and last_yield_epoch columns.
    {
        sqlite3* raw = nullptr;
        CHECK(sqlite3_open(wx::utf8Path(dbPath).c_str(), &raw) == SQLITE_OK);
        const char* legacySql =
            "CREATE TABLE parcels ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "galaxy_x INTEGER NOT NULL, galaxy_y INTEGER NOT NULL, galaxy_z INTEGER NOT NULL,"
            "cell_level INTEGER NOT NULL, cell_x INTEGER NOT NULL, cell_y INTEGER NOT NULL, cell_z INTEGER NOT NULL,"
            "star_idx INTEGER NOT NULL, planet_idx INTEGER NOT NULL,"
            "owner_id INTEGER NOT NULL, owner_name TEXT NOT NULL, title TEXT NOT NULL,"
            "dir_x REAL NOT NULL, dir_y REAL NOT NULL, dir_z REAL NOT NULL,"
            "height_km REAL NOT NULL, radius_m REAL NOT NULL, flags INTEGER NOT NULL,"
            "created_at INTEGER NOT NULL, style INTEGER NOT NULL DEFAULT 0);";
        CHECK(sqlite3_exec(raw, legacySql, nullptr, nullptr, nullptr) == SQLITE_OK);

        sqlite3_stmt* ins = nullptr;
        const char* insSql =
            "INSERT INTO parcels (galaxy_x,galaxy_y,galaxy_z,cell_level,cell_x,cell_y,cell_z,star_idx,planet_idx,"
            "owner_id,owner_name,title,dir_x,dir_y,dir_z,height_km,radius_m,flags,created_at,style) "
            "VALUES (?,?,?,?,?,?,?,?,?, 10, 'Alice', 'Legacy Base', 0.0, 1.0, 0.0, 0.0, 128.0, 1, 1000, 0);";
        CHECK(sqlite3_prepare_v2(raw, insSql, -1, &ins, nullptr) == SQLITE_OK);
        sqlite3_bind_int64(ins, 1, hub.galaxy.x);
        sqlite3_bind_int64(ins, 2, hub.galaxy.y);
        sqlite3_bind_int64(ins, 3, hub.galaxy.z);
        sqlite3_bind_int(ins, 4, hub.star.cell.level);
        sqlite3_bind_int(ins, 5, hub.star.cell.x);
        sqlite3_bind_int(ins, 6, hub.star.cell.y);
        sqlite3_bind_int(ins, 7, hub.star.cell.z);
        sqlite3_bind_int64(ins, 8, int64_t(hub.star.index));
        sqlite3_bind_int(ins, 9, hub.planet);
        CHECK(sqlite3_step(ins) == SQLITE_DONE);
        legacyId = uint64_t(sqlite3_last_insert_rowid(raw));
        sqlite3_finalize(ins);
        sqlite3_close(raw);
    }

    // Reopen with WorldStore: migration adds access_policy (default 1 = Visitors) and last_yield_epoch (default 0).
    {
        server::WorldStore store;
        std::string err;
        CHECK(store.open(wx::utf8Path(dbPath), kOfficialSeed, err));

        PlanetSnapshotMsg snap;
        CHECK(store.loadPlanetSnapshot(hub, snap, err));
        CHECK(snap.parcels.size() == 1);
        CHECK(snap.parcels[0].id == legacyId);
        CHECK(snap.parcels[0].accessPolicy == uint8_t(ParcelAccessPolicy::Visitors));

        // Place LandingPad and HabitatPod as owner Alice (10).
        StructureRecord pad;
        pad.parcelId = legacyId;
        pad.prefabId = build::kPrefabLandingPad;
        pad.x = 10.0f;
        pad.z = 0.0f;
        StructureRecord padOut;
        std::string msg;
        CHECK(store.placeStructure(hub, 10, pad, padOut, msg) == ActionError::Ok);

        StructureRecord hab;
        hab.parcelId = legacyId;
        hab.prefabId = build::kPrefabHabitatPod;
        hab.x = -10.0f;
        hab.z = 0.0f;
        StructureRecord habOut;
        CHECK(store.placeStructure(hub, 10, hab, habOut, msg) == ActionError::Ok);

        // Under Visitors (1): visitor refuel allowed, peer build denied.
        CHECK(store.validateVisitorRefuel(hub, legacyId, 10, msg) == ActionError::Ok);
        StructureRecord bobStruct;
        bobStruct.parcelId = legacyId;
        bobStruct.prefabId = 0;
        bobStruct.x = 5.0f;
        bobStruct.z = 5.0f;
        StructureRecord bobOut;
        CHECK(store.placeStructure(hub, 20, bobStruct, bobOut, msg) == ActionError::PermissionDenied);

        // Non-owner cannot change policy; invalid policy rejected.
        CHECK(store.setParcelPolicy(hub, 20, legacyId, uint8_t(ParcelAccessPolicy::OpenBuild), msg) == ActionError::PermissionDenied);
        CHECK(store.setParcelPolicy(hub, 10, legacyId, 99, msg) == ActionError::InvalidArgument);
        CHECK(store.setParcelPolicy(hub, 10, 99999, uint8_t(ParcelAccessPolicy::Private), msg) == ActionError::NotFound);

        // Owner sets Private (0): visitor refuel is blocked, peer build still denied.
        CHECK(store.setParcelPolicy(hub, 10, legacyId, uint8_t(ParcelAccessPolicy::Private), msg) == ActionError::Ok);
        CHECK(store.validateVisitorRefuel(hub, legacyId, 10, msg) == ActionError::PermissionDenied);
        CHECK(store.placeStructure(hub, 20, bobStruct, bobOut, msg) == ActionError::PermissionDenied);

        // Client-side helper also respects Private.
        ParcelRecord privParcel = snap.parcels[0];
        privParcel.accessPolicy = uint8_t(ParcelAccessPolicy::Private);
        const build::OutpostCapabilities withPad = build::capabilitiesFromCounts(1, 0, 0, 1, 0);
        CHECK(!build::canVisitorLandingPadRefuel(privParcel, withPad, 20, true, 20.0, 100.0, 20.0, 0.0));
        privParcel.accessPolicy = uint8_t(ParcelAccessPolicy::Visitors);
        CHECK(build::canVisitorLandingPadRefuel(privParcel, withPad, 20, true, 20.0, 100.0, 20.0, 0.0));

        // Owner sets OpenBuild (2): visitor refuel allowed AND peer Bob can place & remove structures!
        CHECK(store.setParcelPolicy(hub, 10, legacyId, uint8_t(ParcelAccessPolicy::OpenBuild), msg) == ActionError::Ok);
        CHECK(store.validateVisitorRefuel(hub, legacyId, 10, msg) == ActionError::Ok);
        CHECK(store.placeStructure(hub, 20, bobStruct, bobOut, msg) == ActionError::Ok);
        CHECK(bobOut.ownerId == 20);
        ParcelId removedParcel = 0;
        CHECK(store.removeStructure(hub, 20, bobOut.id, removedParcel, msg) == ActionError::Ok);
        CHECK(removedParcel == legacyId);

        // Migrated parcel has last_yield_epoch == 0: first collect initializes epoch, second after 300s awards yield.
        OutpostYieldResultMsg yr;
        CHECK(store.collectParcelYield(hub, 20, legacyId, 1000, yr) == ActionError::PermissionDenied);
        CHECK(!yr.ok);

        CHECK(store.collectParcelYield(hub, 10, legacyId, 1000, yr) == ActionError::Ok);
        CHECK(!yr.ok);  // initialized last_yield_epoch = 1000

        CHECK(store.collectParcelYield(hub, 10, legacyId, 1300, yr) == ActionError::Ok);
        CHECK(yr.ok);
        CHECK(yr.parcelId == legacyId);
        CHECK(yr.creditsAwarded == 90);  // 18 cr/min * 5 min
        CHECK(std::fabs(yr.materialsAwarded - 2.5) < 1e-6);  // 0.5 mat/min * 5 min

        // Immediate re-collect at 1300 awards nothing (epoch reset).
        CHECK(store.collectParcelYield(hub, 10, legacyId, 1300, yr) == ActionError::Ok);
        CHECK(!yr.ok);
        CHECK(yr.creditsAwarded == 0);

        // Long elapsed time is clamped to storage cap (50 + 150 = 200 cr, 2 + 6 = 8 mat).
        CHECK(store.collectParcelYield(hub, 10, legacyId, 1300 + 86400, yr) == ActionError::Ok);
        CHECK(yr.ok);
        CHECK(yr.creditsAwarded == 200);
        CHECK(std::fabs(yr.materialsAwarded - 8.0) < 1e-6);
    }

    // Reopen DB: verify OpenBuild policy persisted.
    {
        server::WorldStore store;
        std::string err;
        CHECK(store.open(wx::utf8Path(dbPath), kOfficialSeed, err));
        PlanetSnapshotMsg snap;
        CHECK(store.loadPlanetSnapshot(hub, snap, err));
        CHECK(snap.parcels.size() == 1);
        CHECK(snap.parcels[0].accessPolicy == uint8_t(ParcelAccessPolicy::OpenBuild));
    }

    std::filesystem::remove(dbPath);
}

void testLiveServerPolicyAndYield() {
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

    NetClient alice, bob;
    CHECK(alice.connect("127.0.0.1", port, "Alice", 0, err));
    CHECK(bob.connect("127.0.0.1", port, "Bob", 1, err));
    pump(srv, {&alice, &bob}, 30);
    CHECK(alice.state() == ConnectionState::Connected);
    CHECK(bob.state() == ConnectionState::Connected);

    CHECK(alice.subscribePlanet(hub));
    CHECK(bob.subscribePlanet(hub));
    pump(srv, {&alice, &bob}, 20);
    (void)alice.drainSnapshots();
    (void)bob.drainSnapshots();

    // Alice claims a parcel away from the gate plaza.
    const server::PlanetGeometry geom = srv.store().resolvePlanet(hub);
    const dvec3 anchorDir = normalize(dvec3{-geom.gateSiteDir.x, -geom.gateSiteDir.y, -geom.gateSiteDir.z});
    CHECK(alice.claimParcel(hub, "Coop Outpost", anchorDir, 0.0, 128.0f, kParcelPublicVisit, 0) != 0);
    pump(srv, {&alice, &bob}, 25);

    auto aResults = alice.drainActionResults();
    CHECK(!aResults.empty() && aResults.back().error == ActionError::Ok);
    const ParcelId parcelId = aResults.back().createdId;
    CHECK(parcelId != 0);
    (void)bob.drainDeltas();

    // Alice places a HabitatPod and LandingPad.
    StructureRecord hab;
    hab.parcelId = parcelId;
    hab.prefabId = build::kPrefabHabitatPod;
    hab.x = 8.0f;
    CHECK(alice.placeStructure(hub, hab) != 0);
    StructureRecord pad;
    pad.parcelId = parcelId;
    pad.prefabId = build::kPrefabLandingPad;
    pad.x = -8.0f;
    CHECK(alice.placeStructure(hub, pad) != 0);
    pump(srv, {&alice, &bob}, 25);
    (void)alice.drainActionResults();
    (void)bob.drainDeltas();

    // Alice changes policy to OpenBuild: Bob receives ParcelPolicyUpdated delta live.
    CHECK(alice.setParcelPolicy(hub, parcelId, uint8_t(ParcelAccessPolicy::OpenBuild)) != 0);
    pump(srv, {&alice, &bob}, 25);
    auto bDeltas = bob.drainDeltas();
    bool sawPolicyDelta = false;
    for (const auto& d : bDeltas) {
        if (d.kind == DeltaKind::ParcelPolicyUpdated && d.policyParcelId == parcelId &&
            d.parcelAccessPolicy == uint8_t(ParcelAccessPolicy::OpenBuild)) {
            sawPolicyDelta = true;
        }
    }
    CHECK(sawPolicyDelta);

    // Bob can now place a structure on Alice's OpenBuild parcel!
    StructureRecord peerStruct;
    peerStruct.parcelId = parcelId;
    peerStruct.prefabId = 0;
    peerStruct.z = 12.0f;
    CHECK(bob.placeStructure(hub, peerStruct) != 0);
    pump(srv, {&alice, &bob}, 25);
    auto bResults = bob.drainActionResults();
    CHECK(!bResults.empty() && bResults.back().error == ActionError::Ok);

    // Alice switches to Private: Bob's visitor refuel produces NO tip for Alice.
    CHECK(alice.setParcelPolicy(hub, parcelId, uint8_t(ParcelAccessPolicy::Private)) != 0);
    pump(srv, {&alice, &bob}, 20);
    (void)alice.drainVisitorTips();
    RemotePlayerState atHub;
    atHub.zone = ZoneKey{hub.galaxy, true, hub.star, hub.planet};
    bob.sendPlayerState(atHub);
    CHECK(bob.sendVisitorRefuel(hub, parcelId, alice.localPlayerId()));
    pump(srv, {&alice, &bob}, 20);
    CHECK(alice.drainVisitorTips().empty());

    // Alice requests server-side outpost yield collection and receives OutpostYieldResult with matching requestId.
    const uint32_t yReq = alice.collectOutpostYield(hub, parcelId);
    CHECK(yReq != 0);
    pump(srv, {&alice, &bob}, 20);
    auto yRes = alice.drainOutpostYieldResults();
    CHECK(yRes.size() == 1);
    if (!yRes.empty()) {
        CHECK(yRes[0].requestId == yReq);
        CHECK(yRes[0].parcelId == parcelId);
    }

    alice.disconnect();
    bob.disconnect();
    srv.stop();
}

}  // namespace

int main() {
    testProtocolV11();
    testWorldStorePolicyAndMigration();
    testLiveServerPolicyAndYield();
    if (failures > 0) {
        std::printf("test_mp_perms: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("test_mp_perms: all checks passed\n");
    return 0;
}
