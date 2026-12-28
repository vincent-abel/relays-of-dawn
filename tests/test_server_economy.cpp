// The accounts a server keeps: who a pilot is, what he owns, and what he may do with it.
#include <sqlite3.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "build/outpost_ops.h"
#include "build/prefabs.h"
#include "galaxy/galaxy.h"
#include "galaxy/system.h"
#include "galaxy/universe.h"
#include "game/progress.h"
#include "game/server_identity.h"
#include "net/client.h"
#include "net/protocol.h"
#include "server/server.h"
#include "server/world_store.h"
#include "world/codex.h"
#include "world/contracts.h"
#include "world/crafting.h"
#include "world/lore.h"
#include "world/milestones.h"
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

void testWalletSyncRoundTrip() {
    using namespace wx::net;
    CHECK(kProtoVersion == 14);
    CHECK(uint16_t(MsgType::WalletSync) == 96u);

    WalletSyncMsg in;
    in.credits = 2450;
    in.materials = 137.5;
    in.cargo = {3, 0, 12, 5, 1, 0, 8, 2};
    in.rare = {4, 0, 2, 1};
    in.cores = 2;
    in.upgrades.cargoCapacity = 3;
    in.upgrades.extractorRig = 5;
    wx::Contract job;
    job.id = 77;
    job.from = wx::PlanetKey{{0, 0, 0}, {{1, 2, 3, 4}, 5}, 1};
    job.to = wx::PlanetKey{{0, 0, 0}, {{1, 2, 3, 5}, 0}, 2};
    job.fromName = "Here";
    job.toName = "There";
    job.cargo = "Seeds";
    job.distanceLy = 12.5;
    job.reward = 340;
    in.contract = job;
    in.tradeLinks = {job.from, job.to};

    const std::vector<uint8_t> payload = encodeWalletSync(in);
    WalletSyncMsg out;
    CHECK(decodeWalletSync(payload.data(), payload.size(), out));
    CHECK(out.credits == in.credits);
    CHECK(std::fabs(out.materials - in.materials) < 1e-9);
    CHECK(out.cargo == in.cargo);
    CHECK(out.rare == in.rare && out.cores == 2 && out.upgrades.cargoCapacity == 3 && out.upgrades.extractorRig == 5 && out.upgrades.fuelScoop == 0);
    CHECK(out.contract && out.contract->id == 77 && out.contract->to == job.to && out.contract->cargo == "Seeds" && out.contract->reward == 340);
    CHECK(out.tradeLinks == in.tradeLinks);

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
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::RawOre), 0, true, 0, &out, &reason));
        CHECK(!reason.empty());
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::RawOre), -5, true, 50, &out, &reason));
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::RawOre), 10001, true, 100, &out, &reason));
        // Invalid commodity id
        CHECK(!store.executeAuthoritativeTrade(42, hub, 8, 1, true, 10, &out, &reason));
        // Insufficient credits (10 * 150 = 1500 > 1000)
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::Electronics), 10, true, 1500, &out, &reason));
        CHECK(reason == "Insufficient credits");
        // Insufficient cargo on sell
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::Electronics), 1, false, 50, &out, &reason));
        CHECK(reason == "Insufficient cargo");

        // 4. Valid buy & sell round-trip
        CHECK(store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::Electronics), 4, true, 300, &out, &reason));
        CHECK(out.credits == 700);
        CHECK(out.cargo[size_t(Commodity::Electronics)] == 4);

        // Selling more than owned still rejected
        CHECK(!store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::Electronics), 5, false, 450, &out, &reason));
        CHECK(reason == "Insufficient cargo");

        // Valid sell of 3 units
        CHECK(store.executeAuthoritativeTrade(42, hub, uint8_t(Commodity::Electronics), 3, false, 270, &out, &reason));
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

// ---- The same pilot from one connection to the next ----------------------------------------------

const std::string kAliceToken(64, 'a'), kBobToken(64, 'b');

void testIdentityFile() {
    using namespace wx;
    const std::filesystem::path dir = makeTempDir("wx_test_identity");
    const std::string path = (dir / "identities.txt").string();
    std::string error;
    const std::string first = serverIdentity(path, "Play.Example.com", 7777, error);
    CHECK(error.empty() && net::isValidToken(first));
    CHECK(serverIdentity(path, "play.example.com", 7777, error) == first);
    const std::string other = serverIdentity(path, "play.example.com", 7778, error);
    CHECK(net::isValidToken(other) && other != first);
    // The machines of a private network share one, which is no public server's.
    const std::string lan = serverIdentity(path, "192.168.1.20", 7777, error);
    CHECK(net::isValidToken(lan) && lan != first && lan != other);
    for (const char* host : {"localhost", "127.0.0.1", "10.0.0.4", "172.16.0.9", "172.31.0.9", "169.254.1.1", "::1", "den.local", "den"})
        CHECK(serverIdentity(path, host, 7000, error) == lan);
    for (const char* host : {"172.32.0.1", "192.169.1.1", "2130706433", "8.8.8.8", "2001:db8::1", "10.example.com"}) CHECK(serverIdentityKey(host, 1) != "lan");
    CHECK(serverIdentity(path, "play.example.com", 7777, error) == first && error.empty());
#ifndef _WIN32
    const auto mode = std::filesystem::status(path).permissions();
    CHECK((mode & (std::filesystem::perms::group_all | std::filesystem::perms::others_all)) == std::filesystem::perms::none);
#endif
    // A file that is something else is left alone.
    const std::string strange = (dir / "strange.txt").string();
    std::ofstream(strange) << "not ours\n";
    CHECK(serverIdentity(strange, "localhost", 1, error).empty() && !error.empty());
    std::string kept;
    std::ifstream in(strange);
    std::getline(in, kept);
    CHECK(kept == "not ours");
    in.close();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void testPlayersInTheStore() {
    using namespace wx;
    using namespace wx::server;
    const std::filesystem::path dir = makeTempDir("wx_test_players");
    const std::string dbPath = (dir / "players.db").string();
    std::string err;
    PlayerId alice = 0;
    {
        WorldStore store;
        CHECK(store.open(dbPath, kOfficialSeed, err));
        // Accounts and parcels of a server of before, which numbered its players from 1 at each start.
        CHECK(store.adjustWallet(5, 100, 0.0));
        store.close();
        sqlite3* db = nullptr;
        CHECK(sqlite3_open(dbPath.c_str(), &db) == SQLITE_OK);
        CHECK(sqlite3_exec(db, "DROP TABLE players; DELETE FROM sqlite_sequence WHERE name='players'; ALTER TABLE player_wallets DROP COLUMN contract;"
                               "ALTER TABLE player_wallets DROP COLUMN cores; ALTER TABLE player_wallets DROP COLUMN rare_blob; ALTER TABLE player_wallets DROP COLUMN upgrades_blob;", nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close(db);
    }
    {
        WorldStore store;
        CHECK(store.open(dbPath, kOfficialSeed, err));
        CHECK(store.getOrCreateWallet(5).credits == 1100);
        alice = store.playerForToken(kAliceToken, "Alice", 1);
        const PlayerId bob = store.playerForToken(kBobToken, "Alice", 1);      // the name does not make the pilot
        CHECK(alice > 5 && bob > 5 && alice != bob);
        CHECK(store.playerForToken(kAliceToken, "Alicia", 2) == alice);
        const PlayerId guest = store.playerForToken("", "Guest", 2), again = store.playerForToken("", "Guest", 3);
        const PlayerId malformed = store.playerForToken("AAAA", "Guest", 3);
        CHECK(guest != 0 && again != 0 && guest != again && malformed != guest && malformed != again);
        store.close();
    }
    WorldStore store;
    CHECK(store.open(dbPath, kOfficialSeed, err));
    CHECK(store.playerForToken(kAliceToken, "Alice", 9) == alice);
    store.close();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// ---- The account --------------------------------------------------------------------------------

void testAccountActions() {
    using namespace wx;
    using namespace wx::server;
    using Kind = net::AccountActionKind;
    const std::filesystem::path dir = makeTempDir("wx_test_account");
    const std::string dbPath = (dir / "account.db").string();
    std::string err;
    WorldStore store;
    CHECK(store.open(dbPath, kOfficialSeed, err));
    const PlanetKey hub = store.hub();
    const ZoneKey atHub{hub.galaxy, true, hub.star, hub.planet}, elsewhere{hub.galaxy, true, hub.star, hub.planet + 1};
    const PlayerId id = store.playerForToken(kAliceToken, "Alice", 1);
    WalletState w;
    std::string why;
    auto act = [&](Kind kind, uint32_t a = 0, uint64_t b = 0, const ZoneKey* at = nullptr, double units = 0, uint64_t now = 100) {
        net::AccountActionMsg m;
        m.kind = kind;
        m.planet = hub;
        m.a = a;
        m.b = b;
        m.units = units;
        return store.applyAccountAction(id, m, at ? *at : atHub, 0, now, w, why);
    };
    auto account = [&] { return store.getOrCreateWallet(id); };

    // The purchases: at the server's price, on the spot, and not beyond what he has.
    CHECK(act(Kind::BuyMaterials) == ActionError::Ok && w.credits == 1000 - kMaterialsPackCost && std::fabs(w.materials - 150.0) < 1e-9);
    CHECK(act(Kind::BuyMaterials, 0, 0, &elsewhere) != ActionError::Ok && account().credits == w.credits);
    CHECK(act(Kind::BuyCore) == ActionError::Ok && w.credits == 1000 - kMaterialsPackCost - kEnergyCoreCost && w.cores == 1);
    CHECK(act(Kind::BuyCore) != ActionError::Ok && why == "Insufficient credits");
    CHECK(store.adjustWallet(id, 100000, 0.0));
    const int64_t before = account().credits;
    CHECK(act(Kind::BuyUpgrade, 1) == ActionError::Ok && w.upgrades.cargoCapacity == 1 && w.credits == before - upgradeCost(0, kCargoUpgradeBaseCost));
    CHECK(act(Kind::BuyUpgrade, 1, 1) != ActionError::Ok);                     // no pad of his here
    CHECK(act(Kind::BuyUpgrade, 99) != ActionError::Ok && account().upgrades.cargoCapacity == 1);
    CHECK(store.adjustWallet(id, 1000000, 0.0));
    while (account().upgrades.cargoCapacity < ShipUpgrades::kMaxLevel) CHECK(act(Kind::BuyUpgrade, 1) == ActionError::Ok);
    CHECK(act(Kind::BuyUpgrade, 1) != ActionError::Ok);

    // A reward is paid once.
    int64_t credits = account().credits;
    CHECK(act(Kind::ClaimMilestone, 0) == ActionError::Ok && w.credits == credits + milestoneSpec(MilestoneId(0)).rewardCredits);
    CHECK(act(Kind::ClaimMilestone, 0) == ActionError::AlreadyExists && act(Kind::ClaimMilestone, 1000) != ActionError::Ok);
    CHECK(act(Kind::ClaimCodex, 0, 1) == ActionError::Ok && act(Kind::ClaimCodex, 0, 1) != ActionError::Ok && act(Kind::ClaimCodex, 0, 500) != ActionError::Ok);
    CHECK(act(Kind::ClaimCodex, 256, 1) != ActionError::Ok);
    CHECK(act(Kind::ClaimLore, 3) == ActionError::Ok && act(Kind::ClaimLore, 3) != ActionError::Ok && act(Kind::ClaimLore, 900) != ActionError::Ok);
    CHECK(act(Kind::ClaimWormhole, 0, 12345) != ActionError::Ok);
    CHECK(act(Kind(200)) != ActionError::Ok);

    // A contract: one of those offered there, delivered where it goes, paid what the server had said.
    CHECK(act(Kind::AcceptContract, 0, 12345) != ActionError::Ok);
    Universe universe(kOfficialSeed);
    const auto gal = universe.galaxyAt(hub.galaxy);
    const Galaxy galaxy(gal->params);
    const std::vector<Star> stars = galaxy.generateCell(hub.star.cell);
    const StarSystem sys = generateSystem(galaxy, hub.star, stars[hub.star.index]);
    const std::vector<Contract> offered = generateSettlementContracts(galaxy, hub.galaxy, sys, hub.planet, hub, 3);
    CHECK(!offered.empty());
    if (!offered.empty()) {
        const Contract& c = offered.front();
        CHECK(act(Kind::AcceptContract, 0, c.id) == ActionError::Ok && w.contract && w.contract->reward == c.reward);
        CHECK(act(Kind::AcceptContract, 0, c.id) != ActionError::Ok && act(Kind::DeliverContract) != ActionError::Ok);
        CHECK(account().contract && account().contract->to == c.to && account().contract->toName == c.toName);
        credits = account().credits;
        net::AccountActionMsg m;
        m.kind = Kind::DeliverContract;
        m.planet = c.to;
        const ZoneKey there{c.to.galaxy, true, c.to.star, c.to.planet};
        CHECK(store.applyAccountAction(id, m, there, 0, 100, w, why) == ActionError::Ok && w.credits == credits + c.reward && !w.contract);
        CHECK(store.applyAccountAction(id, m, there, 0, 100, w, why) != ActionError::Ok);
    }

    // Mining: no more than the deposit holds, however it is told, and its rare resources once it is empty.
    uint32_t deposit = 0;
    PlanetKey world = hub;
    for (const ResourceNode& n : systemResources(sys, hub.galaxy, hub, true)) {
        if (n.core()) continue;
        deposit = n.id;
        world.planet = n.planet;
        break;
    }
    CHECK(deposit != 0);
    if (deposit != 0) {
        // Somebody else digs it out: nothing for him who only says it is empty.
        CHECK(store.awardEmptiedDeposit(id, world, deposit) && account().rare.empty());
        const PlayerId miner = store.playerForToken(kBobToken, "Bob", 1);
        const ZoneKey onIt{world.galaxy, true, world.star, world.planet};
        net::AccountActionMsg m;
        m.kind = Kind::MineDeposit;
        m.planet = world;
        m.a = deposit;
        m.units = 1000.0;
        CHECK(store.adjustWallet(miner, 0, -100.0, &w) && w.materials == 0.0);
        CHECK(store.applyAccountAction(miner, m, ZoneKey{world.galaxy, true, world.star, -1}, 0, 100, w, why) != ActionError::Ok);
        for (int i = 0; i < 5; ++i) CHECK(store.applyAccountAction(miner, m, onIt, 0, 100, w, why) == ActionError::Ok);
        CHECK(std::fabs(w.materials - play::kDeposit) < 1e-6);
        CHECK(store.depositLeft(miner, world, deposit) < 1e-6 && std::fabs(store.depositLeft(id, world, deposit) - play::kDeposit) < 1e-6);
        m.units = -5.0;
        CHECK(store.applyAccountAction(miner, m, onIt, 0, 100, w, why) != ActionError::Ok);
        m.a = 99999999;
        CHECK(store.applyAccountAction(miner, m, onIt, 0, 100, w, why) != ActionError::Ok);
        CHECK(store.awardEmptiedDeposit(miner, world, deposit) && !store.getOrCreateWallet(miner).rare.empty());
        // Crafting spends what is on the account, and nothing when it is not enough.
        const WalletState had = store.getOrCreateWallet(miner);
        m.kind = Kind::Craft;
        for (uint32_t b = 0; b < uint32_t(kBlueprintCount); ++b) {
            m.a = b;
            const bool can = canCraft(BlueprintId(b), had.materials, had.rare);
            if (can) continue;
            CHECK(store.applyAccountAction(miner, m, onIt, 0, 100, w, why) != ActionError::Ok);
            CHECK(store.getOrCreateWallet(miner).rare.counts == had.rare.counts && store.getOrCreateWallet(miner).materials == had.materials);
        }
    }

    // A trade takes the room the hold has.
    CHECK(store.adjustWallet(id, 10000000, 0.0));
    CHECK(!store.executeAuthoritativeTrade(id, hub, uint8_t(Commodity::RawOre), 9000, true, 10, &w, &why) && why == tradeStatusMessage(TradeStatus::InsufficientCargoSpace));

    // All of it is there again after a restart.
    const WalletState last = account();
    store.close();
    WorldStore again;
    CHECK(again.open(dbPath, kOfficialSeed, err));
    const WalletState kept = again.getOrCreateWallet(again.playerForToken(kAliceToken, "Alice", 200));
    CHECK(kept.playerId == id && kept.credits == last.credits && kept.upgrades.cargoCapacity == ShipUpgrades::kMaxLevel);
    net::AccountActionMsg m;
    m.kind = Kind::ClaimLore;
    m.a = 3;
    CHECK(again.applyAccountAction(id, m, atHub, 0, 300, w, why) == ActionError::AlreadyExists);
    again.close();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// Through the network: the pilot finds his number, his money and his parcel again after a server restart.
void testSamePilotAcrossConnections() {
    using namespace wx;
    using namespace wx::net;
    using namespace wx::server;
    const std::filesystem::path dir = makeTempDir("wx_test_same_pilot");
    ServerConfig cfg;
    cfg.bindHost = "127.0.0.1";
    cfg.port = 0;
    cfg.seed = kOfficialSeed;
    cfg.dbPath = (dir / "server.db").string();
    cfg.lanDiscovery = false;
    PlayerId alice = 0;
    int64_t credits = 0;
    for (int run = 0; run < 2; ++run) {
        GameServer server;
        std::string err;
        CHECK(server.start(cfg, err));
        const PlanetKey hub = server.hubPlanet();
        std::vector<NetClient*> clients;
        auto pump = [&](auto&& done) {
            for (int i = 0; i < 400; ++i) {
                server.step(5);
                for (NetClient* c : clients) c->poll(0.01);
                if (done()) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            return false;
        };
        NetClient stranger, a;
        clients = {&stranger};
        CHECK(stranger.connect("127.0.0.1", server.localPort(), "Alice", 0, err));      // the same name, no token
        CHECK(pump([&] { return stranger.state() == ConnectionState::Connected; }));
        clients.push_back(&a);
        CHECK(a.connect("127.0.0.1", server.localPort(), "Alice", 0, err, 0, kAliceToken));
        std::vector<WalletSyncMsg> wallets;
        CHECK(pump([&] {
            for (auto& w : a.drainWalletSync()) wallets.push_back(w);
            return a.state() == ConnectionState::Connected && !wallets.empty();
        }));
        CHECK(a.localPlayerId() != stranger.localPlayerId());
        if (run == 1) {
            CHECK(a.localPlayerId() == alice && wallets.back().credits == credits);
            // Connecting again while the old link still stands closes the old one.
            NetClient second;
            clients.push_back(&second);
            CHECK(second.connect("127.0.0.1", server.localPort(), "Alice", 0, err, 0, kAliceToken));
            CHECK(pump([&] { return second.state() == ConnectionState::Connected && a.state() != ConnectionState::Connected; }));
            CHECK(second.localPlayerId() == alice && stranger.state() == ConnectionState::Connected);
            second.disconnect();
        } else {
            alice = a.localPlayerId();
            RemotePlayerState ps;
            ps.zone = {hub.galaxy, true, hub.star, hub.planet};
            a.sendPlayerState(ps);
            AccountActionMsg buy;
            buy.kind = AccountActionKind::BuyMaterials;
            buy.planet = hub;
            wallets.clear();
            CHECK(a.accountAction(buy) != 0);
            std::vector<ActionResultMsg> results;
            CHECK(pump([&] {
                for (auto& r : a.drainActionResults()) results.push_back(r);
                for (auto& w : a.drainWalletSync()) wallets.push_back(w);
                return !results.empty() && !wallets.empty();
            }));
            CHECK(!results.empty() && results.back().error == ActionError::Ok && !wallets.empty() && wallets.back().credits == 1000 - kMaterialsPackCost);
            credits = 1000 - kMaterialsPackCost;
        }
        a.disconnect();
        stranger.disconnect();
        server.stop();
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// The pilot's own purse waits while he plays with the one a server keeps, and the file never holds the latter.
void testPurseSetAside() {
    using namespace wx;
    const std::filesystem::path dir = makeTempDir("wx_test_purse");
    const std::string path = (dir / "progress.txt").string();
    std::string error;
    {
        Progress p;
        p.useFile(path);
        p.follow(11, {});
        p.here().credits = 500;
        p.here().hold.cores = 2;
        p.here().notes[PlanetKey{}][101] = {true, 40.0};
        p.here().upgrades.fuelScoop = 2;
        p.openAccount();
        CHECK(p.accountOpen() && p.here().credits == 0 && p.here().upgrades.fuelScoop == 0 && p.here().hold.cores == 0);
        CHECK(p.here().notes[PlanetKey{}][101].seen && p.here().notes[PlanetKey{}][101].left < 0);
        p.here().notes[PlanetKey{}][102] = {true, 10.0};
        p.here().credits = 99999;
        p.here().hold.fuel = 12.0;      // the tank is the ship's, wherever he plays
        p.touch();
        CHECK(p.save(error, 1) && p.here().credits == 99999);
        Progress stopped;               // the game stops here
        stopped.useFile(path);
        stopped.follow(11, {});
        CHECK(stopped.here().credits == 500 && stopped.here().upgrades.fuelScoop == 2 && std::fabs(stopped.here().hold.fuel - 12.0) < 1e-6);
        p.closeAccount();
        CHECK(p.here().credits == 500 && p.here().upgrades.fuelScoop == 2 && p.here().hold.cores == 2 && !p.accountOpen());
        CHECK(p.here().notes[PlanetKey{}][101].left == 40.0 && p.here().notes[PlanetKey{}][102].seen && p.here().notes[PlanetKey{}][102].left < 0);
        p.openAccount();
        p.here().credits = 7;
        p.follow(12, {});
        p.follow(11, {});
        CHECK(p.here().credits == 500);
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    testWalletSyncRoundTrip();
    testWorldStoreWalletAndAntiCheat();
    testServerAuthoritativeEconomyIntegration();
    testIdentityFile();
    testPlayersInTheStore();
    testAccountActions();
    testSamePilotAcrossConnections();
    testPurseSetAside();
    if (gFailures > 0) {
        std::fprintf(stderr, "test_server_economy: %d failure(s)\n", gFailures);
        return 1;
    }
    std::printf("test_server_economy: all checks passed\n");
    return 0;
}
