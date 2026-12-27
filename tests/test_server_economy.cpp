// Unit and integration tests for Protocol v13 server-authoritative economy & anti-cheat validation.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "build/outpost_ops.h"
#include "build/prefabs.h"
#include "net/client.h"
#include "net/protocol.h"
#include "server/server.h"
#include "server/world_store.h"
#include "world/resources.h"

namespace {

int gFailures = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
        ++gFailures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

std::filesystem::path makeTempDir(const char* name) {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path dir = std::filesystem::temp_directory_path() / (std::string(name) + "_" + std::to_string(now));
    std::filesystem::create_directories(dir);
    return dir;
}

void testProtocolV13WalletSyncRoundTrip() {
    using namespace wx::net;
    CHECK(kProtoVersion == 13);
    CHECK(uint16_t(MsgType::WalletSync) == 96u);

    WalletSyncMsg in;
    in.credits = 2450;
    in.materials = 137.5;
    in.cargo = {3, 0, 12, 5, 1, 0, 8, 2};

    const std::vector<uint8_t> payload = encodeWalletSync(in);
    WalletSyncMsg out;
    CHECK(decodeWalletSync(payload.data(), payload.size(), out));
    CHECK(out.credits == in.credits);
    CHECK(std::fabs(out.materials - in.materials) < 1e-9);
    CHECK(out.cargo == in.cargo);

    // Frame round-trip
    const std::vector<uint8_t> frame = encodeFrame(MsgType::WalletSync, payload);
    MsgType decodedType = MsgType::Hello;
    std::vector<uint8_t> decodedPayload;
    size_t consumed = 0;
    CHECK(tryDecodeFrame(frame.data(), frame.size(), decodedType, decodedPayload, consumed) == FrameStatus::Ok);
    CHECK(decodedType == MsgType::WalletSync);
    CHECK(consumed == frame.size());
    WalletSyncMsg framedOut;
    CHECK(decodeWalletSync(decodedPayload.data(), decodedPayload.size(), framedOut));
    CHECK(framedOut.credits == in.credits);
    CHECK(framedOut.cargo == in.cargo);

    // Reject truncated payload
    WalletSyncMsg bad;
    CHECK(!decodeWalletSync(payload.data(), payload.size() - 1, bad));

    // Reject negative credits
    WalletSyncMsg negCredits = in;
    negCredits.credits = -1;
    const std::vector<uint8_t> badCreditsBuf = encodeWalletSync(negCredits);
    CHECK(!decodeWalletSync(badCreditsBuf.data(), badCreditsBuf.size(), bad));

    // Reject negative materials & NaN materials
    WalletSyncMsg negMat = in;
    negMat.materials = -0.5;
    const std::vector<uint8_t> badMatBuf = encodeWalletSync(negMat);
    CHECK(!decodeWalletSync(badMatBuf.data(), badMatBuf.size(), bad));

    WalletSyncMsg nanMat = in;
    nanMat.materials = std::numeric_limits<double>::quiet_NaN();
    const std::vector<uint8_t> nanMatBuf = encodeWalletSync(nanMat);
    CHECK(!decodeWalletSync(nanMatBuf.data(), nanMatBuf.size(), bad));

    // Reject negative cargo slot
    WalletSyncMsg negCargo = in;
    negCargo.cargo[4] = -2;
    const std::vector<uint8_t> badCargoBuf = encodeWalletSync(negCargo);
    CHECK(!decodeWalletSync(badCargoBuf.data(), badCargoBuf.size(), bad));
}

void testWorldStoreWalletAndAntiCheat() {
    using namespace wx;
    using namespace wx::server;

    const std::filesystem::path dir = makeTempDir("wx_test_server_economy_store");
    const std::string dbPath = (dir / "economy.db").string();

    PlanetKey hub;
    {
        WorldStore store;
        std::string err;
        CHECK(store.open(dbPath, kOfficialSeed, err));
        hub = store.hub();

        // 1. Default wallet creation
        const WalletState initial = store.getOrCreateWallet(42);
        CHECK(initial.playerId == 42);
        CHECK(initial.credits == 1000);
        CHECK(std::fabs(initial.materials - 100.0) < 1e-9);
        for (int32_t slot : initial.cargo) CHECK(slot == 0);

        // 2. Negative balance rejection in adjustWallet
        WalletState out;
        CHECK(!store.adjustWallet(42, -1001, 0.0, &out));
        CHECK(!store.adjustWallet(42, 0, -100.5, &out));
        CHECK(store.getOrCreateWallet(42).credits == 1000);
        CHECK(std::fabs(store.getOrCreateWallet(42).materials - 100.0) < 1e-9);

        // 3. Anti-cheat trade rejections
        std::string reason;
        // Invalid quantities: 0, negative, overflow (> 10000)
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::RawOre), 0, true, 10.0, &out, &reason));
        CHECK(!reason.empty());
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::RawOre), -5, true, 10.0, &out, &reason));
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::RawOre), 10001, true, 10.0, &out, &reason));
        // Invalid commodity id
        CHECK(!store.executeAuthoritativeTrade(42, hub, 8, 1, true, 10.0, &out, &reason));
        // Insufficient credits (10 * 150 = 1500 > 1000)
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::Electronics), 10, true, 150.0, &out, &reason));
        CHECK(reason == "Insufficient credits");
        // Insufficient cargo on sell
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::Electronics), 1, false, 50.0, &out, &reason));
        CHECK(reason == "Insufficient cargo");

        // 4. Valid buy & sell round-trip
        CHECK(store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::Electronics), 4, true, 75.0, &out, &reason));
        CHECK(out.credits == 700);
        CHECK(out.cargo[size_t(Commodity::Electronics)] == 4);

        // Selling more than owned still rejected
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::Electronics), 5, false, 90.0, &out, &reason));
        CHECK(reason == "Insufficient cargo");

        // Valid sell of 3 units
        CHECK(store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::Electronics), 3, false, 90.0, &out, &reason));
        CHECK(out.credits == 970);
        CHECK(out.cargo[size_t(Commodity::Electronics)] == 1);

        // 5. Structure material deduction & 50% refund
        const double padCost = prefabMaterialCost(build::kPrefabLandingPad);  // 40.0
        CHECK(std::fabs(padCost - 40.0) < 1e-9);
        CHECK(store.spendStructureMaterials(42, padCost, &out));
        CHECK(std::fabs(out.materials - 60.0) < 1e-9);
        // Underfunded structure spend rejected
        CHECK(!store.spendStructureMaterials(42, 65.0, &out));
        CHECK(std::fabs(store.getOrCreateWallet(42).materials - 60.0) < 1e-9);
        // 50% refund
        const double padRefund = moduleRefund(build::kPrefabLandingPad);  // 20.0
        CHECK(std::fabs(padRefund - 20.0) < 1e-9);
        CHECK(store.refundStructureMaterials(42, padRefund, &out));
        CHECK(std::fabs(out.materials - 80.0) < 1e-9);

        // 6. Yield / bonus crediting
        CHECK(store.adjustWallet(42, 350, 12.5, &out));
        CHECK(out.credits == 1320);
        CHECK(std::fabs(out.materials - 92.5) < 1e-9);

        store.close();
    }

    // 7. Reopen DB and verify full persistence
    {
        WorldStore reopened;
        std::string err;
        CHECK(reopened.open(dbPath, kOfficialSeed, err));
        const WalletState persisted = reopened.getOrCreateWallet(42);
        CHECK(persisted.credits == 1320);
        CHECK(std::fabs(persisted.materials - 92.5) < 1e-9);
        CHECK(persisted.cargo[size_t(Commodity::Electronics)] == 1);
        for (size_t i = 0; i < persisted.cargo.size(); ++i) {
            if (i != size_t(Commodity::Electronics)) CHECK(persisted.cargo[i] == 0);
        }
        reopened.close();
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void testServerAuthoritativeEconomyIntegration() {
    using namespace wx;
    using namespace wx::net;
    using namespace wx::server;

    const std::filesystem::path dir = makeTempDir("wx_test_server_economy_net");
    ServerConfig cfg;
    cfg.bindHost = "127.0.0.1";
    cfg.port = 0;
    cfg.seed = kOfficialSeed;
    cfg.dbPath = (dir / "server.db").string();
    cfg.lanDiscovery = false;

    GameServer server;
    std::string err;
    CHECK(server.start(cfg, err));
    const PlanetKey hub = server.hubPlanet();

    NetClient alice;
    CHECK(alice.connect("127.0.0.1", server.localPort(), "Alice", 0, err));

    auto pump = [&](auto&& predicate, int maxSteps = 200) -> bool {
        for (int i = 0; i < maxSteps; ++i) {
            server.step(5);
            alice.poll(0.01);
            if (predicate()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return false;
    };

    // 1. On Hello, server immediately sends WalletSync with starting balance
    std::vector<WalletSyncMsg> wallets;
    CHECK(pump([&] {
        for (auto& w : alice.drainWalletSync()) wallets.push_back(w);
        return alice.state() == ConnectionState::Connected && !wallets.empty();
    }));
    CHECK(wallets.back().credits == 1000);
    CHECK(std::fabs(wallets.back().materials - 100.0) < 1e-9);
    for (int32_t c : wallets.back().cargo) CHECK(c == 0);

    // 2. Anti-cheat: selling unowned cargo is rejected BEFORE mutating market stock
    CHECK(alice.subscribePlanet(hub));
    CHECK(alice.queryMarket(hub));
    std::vector<MarketSnapshotMsg> snaps;
    CHECK(pump([&] {
        for (auto& s : alice.drainMarketSnapshots()) snaps.push_back(std::move(s));
        return !snaps.empty();
    }));
    const int initialStock = snaps.back().items[size_t(Commodity::RawOre)].stock;

    const uint32_t cheatSellReq = alice.marketTrade(hub, uint8_t(Commodity::RawOre), 5, false);
    CHECK(cheatSellReq != 0);
    std::vector<ActionResultMsg> results;
    CHECK(pump([&] {
        for (auto& r : alice.drainActionResults()) results.push_back(std::move(r));
        return !results.empty();
    }));
    CHECK(results.back().requestId == cheatSellReq);
    CHECK(results.back().error != ActionError::Ok);
    CHECK(results.back().message == "Insufficient cargo");

    // Verify market stock did NOT change
    snaps.clear();
    CHECK(alice.queryMarket(hub));
    CHECK(pump([&] {
        for (auto& s : alice.drainMarketSnapshots()) snaps.push_back(std::move(s));
        return !snaps.empty();
    }));
    CHECK(snaps.back().items[size_t(Commodity::RawOre)].stock == initialStock);

    // 3. Valid buy updates server wallet & pushes WalletSync
    results.clear();
    wallets.clear();
    const uint32_t buyReq = alice.marketTrade(hub, uint8_t(Commodity::RawOre), 2, true);
    CHECK(buyReq != 0);
    CHECK(pump([&] {
        for (auto& r : alice.drainActionResults()) results.push_back(std::move(r));
        for (auto& w : alice.drainWalletSync()) wallets.push_back(w);
        return !results.empty() && !wallets.empty();
    }));
    CHECK(results.back().requestId == buyReq && results.back().error == ActionError::Ok);
    CHECK(wallets.back().credits < 1000);
    CHECK(wallets.back().cargo[size_t(Commodity::RawOre)] == 2);

    // 4. Claim parcel, place LandingPad (40 mat), place another (40 mat), third (40 mat) fails with Insufficient materials!
    results.clear();
    const PlanetGeometry geom = server.store().resolvePlanet(hub);
    const dvec3 farDir = normalize(geom.hasGateSite ? -geom.gateSiteDir : dvec3(0, 1, 0));
    const uint32_t claimReq = alice.claimParcel(hub, "Econ Outpost", farDir, 0.0, 60.0f);
    CHECK(claimReq != 0);
    CHECK(pump([&] {
        for (auto& r : alice.drainActionResults()) results.push_back(std::move(r));
        return !results.empty();
    }));
    CHECK(results.back().requestId == claimReq && results.back().error == ActionError::Ok);
    const ParcelId parcelId = results.back().createdId;

    auto makePad = [&](float x) {
        StructureRecord s;
        s.parcelId = parcelId;
        s.prefabId = build::kPrefabLandingPad;  // costs 40.0 materials
        s.x = x;
        s.y = 0.0f;
        s.z = 0.0f;
        s.scale = 1.0f;
        return s;
    };

    // First pad: 100 -> 60 materials
    results.clear();
    wallets.clear();
    const uint32_t p1 = alice.placeStructure(hub, makePad(0.0f));
    CHECK(pump([&] {
        for (auto& r : alice.drainActionResults()) results.push_back(std::move(r));
        for (auto& w : alice.drainWalletSync()) wallets.push_back(w);
        return !results.empty() && !wallets.empty();
    }));
    CHECK(results.back().requestId == p1 && results.back().error == ActionError::Ok);
    const StructureId pad1Id = results.back().createdId;
    CHECK(std::fabs(wallets.back().materials - 60.0) < 1e-9);

    // Second pad: 60 -> 20 materials
    results.clear();
    wallets.clear();
    const uint32_t p2 = alice.placeStructure(hub, makePad(12.0f));
    CHECK(pump([&] {
        for (auto& r : alice.drainActionResults()) results.push_back(std::move(r));
        for (auto& w : alice.drainWalletSync()) wallets.push_back(w);
        return !results.empty() && !wallets.empty();
    }));
    CHECK(results.back().requestId == p2 && results.back().error == ActionError::Ok);
    CHECK(std::fabs(wallets.back().materials - 20.0) < 1e-9);

    // Third pad: 20 < 40 -> rejected with "Insufficient materials"
    results.clear();
    const uint32_t p3 = alice.placeStructure(hub, makePad(-12.0f));
    CHECK(pump([&] {
        for (auto& r : alice.drainActionResults()) results.push_back(std::move(r));
        return !results.empty();
    }));
    CHECK(results.back().requestId == p3 && results.back().error != ActionError::Ok);
    CHECK(results.back().message == "Insufficient materials");

    // 5. Remove first pad -> 50% refund (+20 materials -> 40.0 materials) & WalletSync pushed
    results.clear();
    wallets.clear();
    const uint32_t remReq = alice.removeStructure(hub, pad1Id);
    CHECK(pump([&] {
        for (auto& r : alice.drainActionResults()) results.push_back(std::move(r));
        for (auto& w : alice.drainWalletSync()) wallets.push_back(w);
        return !results.empty() && !wallets.empty();
    }));
    CHECK(results.back().requestId == remReq && results.back().error == ActionError::Ok);
    CHECK(std::fabs(wallets.back().materials - 40.0) < 1e-9);

    alice.disconnect();
    server.stop();

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    testProtocolV13WalletSyncRoundTrip();
    testWorldStoreWalletAndAntiCheat();
    testServerAuthoritativeEconomyIntegration();
    if (gFailures > 0) {
        std::fprintf(stderr, "test_server_economy: %d failure(s)\n", gFailures);
        return 1;
    }
    std::printf("test_server_economy: all checks passed\n");
    return 0;
}
