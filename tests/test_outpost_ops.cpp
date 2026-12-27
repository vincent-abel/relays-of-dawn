// Unit tests for functional outpost module operations (build/outpost_ops.h),
// plus integration checks with probe scan lock, trade margin bonuses, and progress persistence.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "build/outpost_ops.h"
#include "build/prefabs.h"
#include "game/progress.h"
#include "scan/probes.h"
#include "test_dirs.h"
#include "world/trade.h"

using namespace wx;
using namespace wx::build;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

namespace {

StructureRecord makeStruct(StructureId id, ParcelId parcelId, uint16_t prefabId) {
    StructureRecord s;
    s.id = id;
    s.parcelId = parcelId;
    s.prefabId = prefabId;
    return s;
}

void testPrefabIdAlignment() {
    const PrefabDesc* hab = getPrefab(kPrefabHabitatPod);
    const PrefabDesc* tower = getPrefab(kPrefabWatchTower);
    const PrefabDesc* pad = getPrefab(kPrefabLandingPad);
    const PrefabDesc* beacon = getPrefab(kPrefabBeaconPylon);
    CHECK(hab && std::string(hab->name) == "HabitatPod");
    CHECK(tower && std::string(tower->name) == "WatchTower");
    CHECK(pad && std::string(pad->name) == "LandingPad");
    CHECK(beacon && std::string(beacon->name) == "BeaconPylon");
}

void testCapabilityAggregationAndFiltering() {
    const std::vector<StructureRecord> structures = {
        makeStruct(1, 10, 0),                   // FoundationSlab (non-ops)
        makeStruct(2, 10, kPrefabHabitatPod),   // Hab #1 on parcel 10
        makeStruct(3, 10, kPrefabHabitatPod),   // Hab #2 on parcel 10
        makeStruct(4, 10, kPrefabWatchTower),   // Tower #1 on parcel 10
        makeStruct(5, 10, kPrefabLandingPad),   // Pad #1 on parcel 10
        makeStruct(6, 10, kPrefabBeaconPylon),  // Beacon #1 on parcel 10
        makeStruct(7, 10, 11),                  // ParkPlanter (non-ops)
        makeStruct(8, 20, kPrefabWatchTower),   // Tower #2 on parcel 20
        makeStruct(9, 20, kPrefabBeaconPylon),  // Beacon #2 on parcel 20
    };

    const OutpostCapabilities p10 = computeOutpostCapabilities(structures, 10);
    CHECK(p10.totalStructures == 7);
    CHECK(p10.habitatCount == 2);
    CHECK(p10.watchtowerCount == 1);
    CHECK(p10.landingPadCount == 1);
    CHECK(p10.beaconPylonCount == 1);
    CHECK(p10.hasAnyOps());
    CHECK(std::fabs(p10.creditsPerMin - 36.0) < 1e-9);
    CHECK(std::fabs(p10.materialsPerMin - 1.0) < 1e-9);
    CHECK(p10.creditStorageCap == 50 + 150 * 2);
    CHECK(std::fabs(p10.materialStorageCap - (2.0 + 6.0 * 2.0)) < 1e-9);
    CHECK(std::fabs(p10.watchtowerScanBonus - 0.15) < 1e-9);
    CHECK(std::fabs(p10.watchtowerScanMultiplier - 1.15) < 1e-9);
    CHECK(std::fabs(p10.localScannerRadiusMult - 1.15) < 1e-9);
    CHECK(p10.hasLandingPad);
    CHECK(std::fabs(p10.beaconTradeBonus - 0.04) < 1e-9);
    CHECK(p10.isNavBeacon);

    const OutpostCapabilities p20 = computeOutpostCapabilities(structures, 20);
    CHECK(p20.totalStructures == 2);
    CHECK(p20.habitatCount == 0);
    CHECK(p20.creditStorageCap == 0);
    CHECK(std::fabs(p20.materialStorageCap) < 1e-9);
    CHECK(p20.watchtowerCount == 1);
    CHECK(!p20.hasLandingPad);
    CHECK(p20.beaconPylonCount == 1);

    const OutpostCapabilities all = computeOutpostCapabilities(structures, 0);
    const OutpostCapabilities combined = combineOutpostCapabilities(p10, p20);
    CHECK(all.totalStructures == 9 && combined.totalStructures == 9);
    CHECK(all.watchtowerCount == 2 && combined.watchtowerCount == 2);
    CHECK(std::fabs(all.watchtowerScanBonus - 0.30) < 1e-9);
    CHECK(std::fabs(combined.watchtowerScanMultiplier - 1.30) < 1e-9);
    CHECK(std::fabs(all.beaconTradeBonus - 0.08) < 1e-9);
    CHECK(std::fabs(combined.beaconTradeBonus - 0.08) < 1e-9);
}

void testBonusCaps() {
    // 6 watchtowers -> capped at +60% (1.60x)
    // 7 beacon pylons -> capped at +16%
    const OutpostCapabilities capped = capabilitiesFromCounts(20, 3, 6, 2, 7);
    CHECK(std::fabs(capped.watchtowerScanBonus - kWatchtowerScanBonusCap) < 1e-9);
    CHECK(std::fabs(capped.watchtowerScanMultiplier - 1.60) < 1e-9);
    CHECK(std::fabs(capped.beaconTradeBonus - kBeaconTradeBonusCap) < 1e-9);
    CHECK(capped.hasLandingPad);
    CHECK(capped.isNavBeacon);

    // Combining two maxed-out outposts still respects caps.
    const OutpostCapabilities merged = combineOutpostCapabilities(capped, capped);
    CHECK(std::fabs(merged.watchtowerScanBonus - kWatchtowerScanBonusCap) < 1e-9);
    CHECK(std::fabs(merged.beaconTradeBonus - kBeaconTradeBonusCap) < 1e-9);

    // Empty / non-ops outpost
    const OutpostCapabilities empty = capabilitiesFromCounts(5, 0, 0, 0, 0);
    CHECK(!empty.hasAnyOps());
    CHECK(!empty.hasLandingPad);
    CHECK(!empty.isNavBeacon);
    CHECK(empty.creditStorageCap == 0);
    CHECK(std::fabs(empty.watchtowerScanMultiplier - 1.0) < 1e-9);
    CHECK(std::fabs(empty.beaconTradeBonus) < 1e-9);
}

void testPassiveYieldAndStorageCap() {
    const OutpostCapabilities caps = capabilitiesFromCounts(1, 1, 0, 0, 0);
    CHECK(caps.creditStorageCap == 200);          // 50 + 150 * 1
    CHECK(std::fabs(caps.materialStorageCap - 8.0) < 1e-9);  // 2 + 6 * 1

    // Zero or negative elapsed seconds -> zero yield
    CHECK(computeOutpostYield(caps, 0.0).credits == 0);
    CHECK(computeOutpostYield(caps, -10.0).credits == 0);

    // 1 minute -> 18 cr, 0.5 mat, not capped
    const OutpostYieldSnapshot oneMin = computeOutpostYield(caps, 60.0);
    CHECK(oneMin.credits == 18);
    CHECK(std::fabs(oneMin.materials - 0.5) < 1e-9);
    CHECK(!oneMin.capped);

    // 5 minutes -> 90 cr, 2.5 mat, not capped
    const OutpostYieldSnapshot fiveMin = computeOutpostYield(caps, 300.0);
    CHECK(fiveMin.credits == 90);
    CHECK(std::fabs(fiveMin.materials - 2.5) < 1e-9);
    CHECK(!fiveMin.capped);

    // 60 minutes -> clamped to 200 cr and 8.0 mat, capped == true
    const OutpostYieldSnapshot oneHour = computeOutpostYield(caps, 3600.0);
    CHECK(oneHour.credits == 200);
    CHECK(std::fabs(oneHour.materials - 8.0) < 1e-9);
    CHECK(oneHour.capped);

    // Accumulator lifecycle
    OutpostYieldAccumulator acc;
    CHECK(acc.preview(caps, 1000).credits == 0);  // uninitialized epoch
    CHECK(acc.collect(caps, 1000).credits == 0);  // initializes epoch to 1000
    CHECK(acc.lastCollectEpoch == 1000);

    const OutpostYieldSnapshot preview = acc.preview(caps, 1180);  // +3 min
    CHECK(preview.credits == 54);
    CHECK(std::fabs(preview.materials - 1.5) < 1e-9);
    CHECK(acc.lastCollectEpoch == 1000);  // preview does not mutate

    const OutpostYieldSnapshot collected = acc.collect(caps, 1180);
    CHECK(collected.credits == 54);
    CHECK(std::fabs(collected.materials - 1.5) < 1e-9);
    CHECK(acc.lastCollectEpoch == 1180);

    // Immediately collecting again yields 0
    CHECK(acc.collect(caps, 1180).credits == 0);

    // Reset moves epoch forward
    acc.reset(2000);
    CHECK(acc.lastCollectEpoch == 2000);
    CHECK(acc.preview(caps, 2060).credits == 18);
}

void testLandingPadRefuelEligibility() {
    const OutpostCapabilities withPad = capabilitiesFromCounts(1, 0, 0, 1, 0);
    const OutpostCapabilities noPad = capabilitiesFromCounts(1, 1, 0, 0, 0);

    // Eligible when pad exists, fuel < 99%, and cooldown elapsed
    CHECK(canLandingPadRefuel(withPad, 50.0, 100.0, 20.0, 0.0));
    CHECK(canLandingPadRefuel(withPad, 98.5, 100.0, 20.0, 0.0));

    // Not eligible without pad
    CHECK(!canLandingPadRefuel(noPad, 50.0, 100.0, 20.0, 0.0));

    // Not eligible when fuel >= 99%
    CHECK(!canLandingPadRefuel(withPad, 99.0, 100.0, 20.0, 0.0));
    CHECK(!canLandingPadRefuel(withPad, 100.0, 100.0, 20.0, 0.0));

    // Not eligible during cooldown
    CHECK(!canLandingPadRefuel(withPad, 50.0, 100.0, 12.0, 10.0, 5.0));
    CHECK(canLandingPadRefuel(withPad, 50.0, 100.0, 15.0, 10.0, 5.0));
}

void testWatchtowerScanIntegration() {
    Signature sig;
    sig.key = PlanetKey{{0, 0, 0}, {{1, 0, 0, 0}, 0}, 2};
    sig.category = SignatureCategory::Mineral;
    sig.pos = {2.0, 0.0, 0.0};
    sig.signal.gravitic = 0.40f;
    sig.signal.signatureRadius = 1.0f;
    sig.strength = 0.40f;

    ProbeFormation f;
    f.kind = Formation::Tetra4;
    f.centre = sig.pos;
    f.step = 2;  // wide enough that base lock < 100%

    const int baseLock = scanLock(f, ScanScale::System, sig, nullptr, 1.0);
    const OutpostCapabilities twoTowers = capabilitiesFromCounts(2, 0, 2, 0, 0);
    const int boostedLock = scanLock(f, ScanScale::System, sig, nullptr, twoTowers.watchtowerScanMultiplier);
    CHECK(baseLock > 0 && baseLock < 100);
    CHECK(boostedLock > baseLock);
}

void testBeaconTradeAndNavIntegration() {
    CHECK(applyBeaconBuyDiscount(100, 0.04) == 96);
    CHECK(applyBeaconBuyDiscount(100, 0.16) == 84);
    CHECK(applyBeaconBuyDiscount(100, 0.50) == 84);  // clamped to 16%
    CHECK(applyBeaconSellBonus(100, 0.04) == 104);
    CHECK(applyBeaconSellBonus(100, 0.16) == 116);
    CHECK(applyBeaconSellBonus(100, 0.50) == 116);   // clamped to 16%

    const PlanetKey key{{0, 0, 0}, {{1, 1, 0, 0}, 0}, 1};
    const uint64_t seed = 987654321ull;
    MarketState m = generateMarket(seed, key, "Frontier Alpha", MarketProfile::PlayerOutpost, 6, 1000);
    const OutpostCapabilities threeBeacons = capabilitiesFromCounts(3, 0, 0, 0, 3);  // +12%

    const int64_t baseBuy = marketBuyPrice(m, seed, Commodity::Electronics, 0.0);
    const int64_t bonusBuy = marketBuyPrice(m, seed, Commodity::Electronics, threeBeacons.beaconTradeBonus);
    const int64_t baseSell = marketSellPrice(m, seed, Commodity::Electronics, 0.0);
    const int64_t bonusSell = marketSellPrice(m, seed, Commodity::Electronics, threeBeacons.beaconTradeBonus);
    CHECK(bonusBuy < baseBuy);
    CHECK(bonusSell > baseSell);

    // High-visibility navigation beacon signature
    Planet p;
    p.name = "Kepler-4";
    p.posKm = {kAuKm, 0.0, 0.0};
    const Signature normalSig = outpostSignature(p, key, false);
    const Signature beaconSig = outpostSignature(p, key, true);
    CHECK(beaconSig.signal.signatureRadius > normalSig.signal.signatureRadius);
    CHECK(beaconSig.signal.em >= normalSig.signal.em);
    CHECK(beaconSig.place.find("[Beacon]") != std::string::npos);
}

void testProgressYieldEpochPersistence() {
    const std::filesystem::path dir = testDirectory("outpost_ops");
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "progress.txt").string();
    std::error_code ec;
    std::filesystem::remove(path, ec);

    const uint64_t seed = 424242ull;
    {
        Progress prog;
        prog.useFile(path);
        prog.follow(seed, PlanetKey{});
        prog.here().outpostCollectEpoch[100001] = 1700000123ull;
        prog.here().outpostCollectEpoch[100002] = 1700000999ull;
        prog.touch();
        std::string err;
        CHECK(prog.save(err, 1700001000ull));
    }
    {
        Progress prog;
        prog.useFile(path);
        prog.follow(seed, PlanetKey{});
        const auto& epochs = prog.here().outpostCollectEpoch;
        CHECK(epochs.size() == 2);
        CHECK(epochs.at(100001) == 1700000123ull);
        CHECK(epochs.at(100002) == 1700000999ull);
    }
    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main() {
    testPrefabIdAlignment();
    testCapabilityAggregationAndFiltering();
    testBonusCaps();
    testPassiveYieldAndStorageCap();
    testLandingPadRefuelEligibility();
    testWatchtowerScanIntegration();
    testBeaconTradeAndNavIntegration();
    testProgressYieldEpochPersistence();

    if (failures > 0) {
        std::printf("test_outpost_ops: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("test_outpost_ops: all checks passed\n");
    return 0;
}
