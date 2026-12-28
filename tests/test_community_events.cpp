// Tests for Galactic Community Events: cycle rotation, contribution & rollover logic,
// Protocol v12 CommunityEventSync codec, SQLite WorldStore persistence, and server broadcast.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "core/paths.h"
#include "build/outpost_ops.h"
#include "build/prefabs.h"
#include "net/client.h"
#include "net/protocol.h"
#include "server/server.h"
#include "server/world_store.h"
#include "world/community_event.h"

using namespace wx;
using namespace wx::net;
using namespace wx::server;

static int gFails = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "]: " #cond  \
                      << "\n";                                                   \
            ++gFails;                                                            \
        }                                                                        \
    } while (0)

namespace {

void pump(GameServer& srv, NetClient& c1, NetClient* c2, int iters = 40) {
    for (int i = 0; i < iters; ++i) {
        srv.step(5);
        c1.poll(0.01);
        if (c2) c2->poll(0.01);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

void testRotationAndContribution() {
    // Cycle 0 clamps to 1.
    const CommunityEventState c0 = makeCommunityEvent(0);
    const CommunityEventState c1 = makeCommunityEvent(1);
    CHECK(c0.cycleId == 1);
    CHECK(c1.cycleId == 1);
    CHECK(c1.kind == CommunityGoalKind::ReigniteRelays);
    CHECK(c1.target == 5);
    CHECK(c1.progress == 0);
    CHECK(c1.rewardCredits == 500);
    CHECK(c1.rewardXp == 250);
    CHECK(!c1.title.empty());

    const CommunityEventState c2 = makeCommunityEvent(2);
    CHECK(c2.cycleId == 2);
    CHECK(c2.kind == CommunityGoalKind::DiscoverWorlds);
    CHECK(c2.target == 15);
    CHECK(!c2.title.empty());

    const CommunityEventState c3 = makeCommunityEvent(3);
    CHECK(c3.cycleId == 3);
    CHECK(c3.kind == CommunityGoalKind::TradeVolume);
    CHECK(c3.target == 250);
    CHECK(!c3.title.empty());

    const CommunityEventState c4 = makeCommunityEvent(4);
    CHECK(c4.cycleId == 4);
    CHECK(c4.kind == CommunityGoalKind::BuildOutpostModules);
    CHECK(c4.target == 12);
    CHECK(!c4.title.empty());

    // Cycle 5 wraps back to ReigniteRelays.
    const CommunityEventState c5 = makeCommunityEvent(5);
    CHECK(c5.cycleId == 5);
    CHECK(c5.kind == CommunityGoalKind::ReigniteRelays);
    CHECK(c5.target == c1.target);
    CHECK(c5.title == c1.title);

    // Non-matching and zero contributions do not advance progress.
    CommunityEventState ev = makeCommunityEvent(1);
    CHECK(std::fabs(communityProgressPct(ev) - 0.0f) < 1e-4f);
    CHECK(!contributeCommunityEvent(ev, CommunityGoalKind::DiscoverWorlds, 3));
    CHECK(ev.progress == 0);
    CHECK(!contributeCommunityEvent(ev, CommunityGoalKind::ReigniteRelays, 0));
    CHECK(ev.progress == 0);

    // Matching contributions advance progress and compute percentage.
    CHECK(!contributeCommunityEvent(ev, CommunityGoalKind::ReigniteRelays, 2));
    CHECK(ev.cycleId == 1);
    CHECK(ev.progress == 2);
    CHECK(std::fabs(communityProgressPct(ev) - 40.0f) < 1e-3f);

    CHECK(!contributeCommunityEvent(ev, CommunityGoalKind::ReigniteRelays, 2));
    CHECK(ev.progress == 4);
    CHECK(std::fabs(communityProgressPct(ev) - 80.0f) < 1e-3f);

    // Reaching target completes and rolls over to cycle 2.
    CHECK(contributeCommunityEvent(ev, CommunityGoalKind::ReigniteRelays, 1));
    CHECK(ev.cycleId == 2);
    CHECK(ev.kind == CommunityGoalKind::DiscoverWorlds);
    CHECK(ev.progress == 0);
    CHECK(ev.target == 15);
    CHECK(std::fabs(communityProgressPct(ev) - 0.0f) < 1e-4f);

    // Overshoot also completes and rolls over cleanly.
    CHECK(contributeCommunityEvent(ev, CommunityGoalKind::DiscoverWorlds, 999));
    CHECK(ev.cycleId == 3);
    CHECK(ev.kind == CommunityGoalKind::TradeVolume);
    CHECK(ev.progress == 0);
}

void testProtocolV12Codec() {
    CHECK(kProtoVersion >= 12);
    CHECK(uint16_t(MsgType::CommunityEventSync) == 95);

    CommunityEventSyncMsg in;
    in.cycleId = 7;
    in.kind = uint8_t(CommunityGoalKind::TradeVolume);
    in.progress = 120;
    in.target = 250;
    in.rewardCredits = 550;
    in.rewardXp = 275;
    in.justCompleted = true;
    in.title = "Deliver 250 Trade Cargo Units";

    const std::vector<uint8_t> payload = encodeCommunityEventSync(in);
    const std::vector<uint8_t> frame = encodeFrame(MsgType::CommunityEventSync, payload);

    MsgType frameType = MsgType::Hello;
    std::vector<uint8_t> decodedPayload;
    size_t consumed = 0;
    CHECK(tryDecodeFrame(frame.data(), frame.size(), frameType, decodedPayload, consumed) == FrameStatus::Ok);
    CHECK(frameType == MsgType::CommunityEventSync);
    CHECK(consumed == frame.size());

    CommunityEventSyncMsg out;
    CHECK(decodeCommunityEventSync(decodedPayload.data(), decodedPayload.size(), out));
    CHECK(out.cycleId == in.cycleId);
    CHECK(out.kind == in.kind);
    CHECK(out.progress == in.progress);
    CHECK(out.target == in.target);
    CHECK(out.rewardCredits == in.rewardCredits);
    CHECK(out.rewardXp == in.rewardXp);
    CHECK(out.justCompleted == in.justCompleted);
    CHECK(out.title == in.title);

    // Truncated payload must fail.
    CHECK(!decodeCommunityEventSync(decodedPayload.data(), decodedPayload.size() - 1, out));

    // Invalid cycleId (0), kind (>= Count), target (0), negative rewards must fail.
    CommunityEventSyncMsg bad = in;
    bad.cycleId = 0;
    auto badBytes = encodeCommunityEventSync(bad);
    CHECK(!decodeCommunityEventSync(badBytes.data(), badBytes.size(), out));

    bad = in;
    bad.kind = uint8_t(CommunityGoalKind::Count);
    badBytes = encodeCommunityEventSync(bad);
    CHECK(!decodeCommunityEventSync(badBytes.data(), badBytes.size(), out));

    bad = in;
    bad.target = 0;
    badBytes = encodeCommunityEventSync(bad);
    CHECK(!decodeCommunityEventSync(badBytes.data(), badBytes.size(), out));

    bad = in;
    bad.rewardCredits = -10;
    badBytes = encodeCommunityEventSync(bad);
    CHECK(!decodeCommunityEventSync(badBytes.data(), badBytes.size(), out));

    bad = in;
    bad.rewardXp = -1;
    badBytes = encodeCommunityEventSync(bad);
    CHECK(!decodeCommunityEventSync(badBytes.data(), badBytes.size(), out));
}

void testWorldStorePersistence() {
    const std::filesystem::path tmpDb =
        std::filesystem::temp_directory_path() / "wx_test_community_events_store.db";
    std::error_code ec;
    std::filesystem::remove(tmpDb, ec);

    std::string err;
    {
        WorldStore store;
        CHECK(store.open(wx::utf8Path(tmpDb), kOfficialSeed, err));

        // Empty DB yields default cycle 1.
        CommunityEventState loaded;
        CHECK(store.loadCommunityEvent(loaded, err));
        CHECK(loaded.cycleId == 1);
        CHECK(loaded.kind == CommunityGoalKind::ReigniteRelays);
        CHECK(loaded.progress == 0);
        CHECK(loaded.target == 5);

        // Advance and persist.
        CommunityEventState saved = makeCommunityEvent(3);
        saved.progress = 175;
        CHECK(store.saveCommunityEvent(saved, err));

        // Overwrite singleton row.
        saved.progress = 210;
        CHECK(store.saveCommunityEvent(saved, err));
    }

    // Reopen from disk and verify persistence.
    {
        WorldStore store;
        CHECK(store.open(wx::utf8Path(tmpDb), kOfficialSeed, err));
        CommunityEventState loaded;
        CHECK(store.loadCommunityEvent(loaded, err));
        CHECK(loaded.cycleId == 3);
        CHECK(loaded.kind == CommunityGoalKind::TradeVolume);
        CHECK(loaded.progress == 210);
        CHECK(loaded.target == 250);
        CHECK(loaded.rewardCredits == 550);
        CHECK(loaded.rewardXp == 275);
        CHECK(loaded.title == "Deliver 250 Trade Cargo Units");
    }

    std::filesystem::remove(tmpDb, ec);
}

void testServerSyncAndCompletionBroadcast() {
    const std::filesystem::path tmpDb =
        std::filesystem::temp_directory_path() / "wx_test_community_events_srv.db";
    std::error_code ec;
    std::filesystem::remove(tmpDb, ec);

    // Pre-seed the DB at cycle 4 (BuildOutpostModules), progress 11 / 12 (1 module away from completion).
    std::string err;
    {
        WorldStore seedStore;
        CHECK(seedStore.open(wx::utf8Path(tmpDb), kOfficialSeed, err));
        CommunityEventState ev = makeCommunityEvent(4);
        ev.progress = ev.target - 1;
        CHECK(seedStore.saveCommunityEvent(ev, err));
    }

    GameServer srv;
    ServerConfig cfg;
    cfg.bindHost = "127.0.0.1";
    cfg.port = 0;
    cfg.seed = kOfficialSeed;
    cfg.dbPath = wx::utf8Path(tmpDb);
    CHECK(srv.start(cfg, err));

    NetClient c1, c2;
    CHECK(c1.connect("127.0.0.1", srv.localPort(), "Nova", 0, err));
    CHECK(c2.connect("127.0.0.1", srv.localPort(), "Orion", 1, err));
    pump(srv, c1, &c2, 60);

    CHECK(c1.state() == ConnectionState::Connected);
    CHECK(c2.state() == ConnectionState::Connected);

    // Both clients must have received the initial CommunityEventSync on Hello.
    auto ev1 = c1.drainCommunityEvents();
    auto ev2 = c2.drainCommunityEvents();
    CHECK(!ev1.empty());
    CHECK(!ev2.empty());
    if (!ev1.empty()) {
        CHECK(ev1.back().cycleId == 4);
        CHECK(ev1.back().kind == uint8_t(CommunityGoalKind::BuildOutpostModules));
        CHECK(ev1.back().progress == 11);
        CHECK(ev1.back().target == 12);
        CHECK(!ev1.back().justCompleted);
    }

    // c1 claims a parcel on the hub planet and places 1 structure to complete cycle 4 -> rollover to cycle 5.
    const PlanetKey hub = c1.hubPlanet();
    const uint32_t claimReq = c1.claimParcel(hub, "Frontier Outpost", dvec3{0, 1, 0}, 0.0, kDefaultParcelRadiusM);
    CHECK(claimReq != 0);
    pump(srv, c1, &c2, 40);

    ParcelId parcelId = 0;
    for (const auto& res : c1.drainActionResults()) {
        if (res.requestId == claimReq && res.error == ActionError::Ok) {
            parcelId = res.createdId;
        }
    }
    CHECK(parcelId != 0);

    StructureRecord st;
    st.parcelId = parcelId;
    st.prefabId = build::kPrefabLandingPad;
    st.x = 10.0f;
    st.z = 0.0f;
    const uint32_t placeReq = c1.placeStructure(hub, st);
    CHECK(placeReq != 0);
    pump(srv, c1, &c2, 50);

    bool placeOk = false;
    for (const auto& res : c1.drainActionResults()) {
        if (res.requestId == placeReq && res.error == ActionError::Ok) {
            placeOk = true;
        }
    }
    CHECK(placeOk);

    // Both clients must receive the completion broadcast with justCompleted == true and cycleId == 5.
    ev1 = c1.drainCommunityEvents();
    ev2 = c2.drainCommunityEvents();
    CHECK(!ev1.empty());
    CHECK(!ev2.empty());
    if (!ev1.empty()) {
        CHECK(ev1.back().justCompleted);
        CHECK(ev1.back().cycleId == 5);
        CHECK(ev1.back().kind == uint8_t(CommunityGoalKind::ReigniteRelays));
        CHECK(ev1.back().progress == 0);
    }
    if (!ev2.empty()) {
        CHECK(ev2.back().justCompleted);
        CHECK(ev2.back().cycleId == 5);
        CHECK(ev2.back().progress == 0);
    }

    c1.disconnect();
    c2.disconnect();
    srv.stop();
    std::filesystem::remove(tmpDb, ec);
    std::filesystem::remove(wx::fsPath(wx::utf8Path(tmpDb) + ".key"), ec);
}

}  // namespace

int main() {
    testRotationAndContribution();
    testProtocolV12Codec();
    testWorldStorePersistence();
    testServerSyncAndCompletionBroadcast();

    if (gFails > 0) {
        std::cerr << "test_community_events: " << gFails << " failure(s)\n";
        return 1;
    }
    std::cout << "test_community_events: PASS\n";
    return 0;
}
